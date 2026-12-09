/* Export the actual display lists and palette-indexed textures from the local
 * cartridge. Run in the DS game with an empty fs_homepath for packaging. */
static fileHandle_t dsExportShaders;
static qboolean dsExportMaterials[4096][16][3][3];

static void DS_ExportMaterial(const dsMat_t *mat, char *name) {
	const dsTex_t *texture = DS_ShaderTex(mat->sh);
	const int w = mat->imgW, h = mat->imgH;
	const int bw = texture ? 8 << texture->sLog : w;
	const int bh = texture ? 8 << texture->tLog : h;
	byte *tga, *pixels = NULL;
	int x, y, pixelBytes = 0;
	char path[MAX_QPATH];
	const char *cull[] = { "none", "back", "front" };
	const char *stage[] = { "", "alphaFunc GE128 depthWrite", "blendFunc blend" };

	Com_sprintf(name,MAX_QPATH,"models/ds_tex/d%d_%d_%d_%d",mat->sh,mat->variant,mat->blend,mat->cull);
	if (mat->sh+1 >= ARRAY_LEN(dsExportMaterials) ||
	    dsExportMaterials[mat->sh+1][mat->variant][mat->blend][mat->cull]) return;
	tga = calloc(1,18+w*h*4);
	if (!tga) return;
	if (texture && texture->start<texture->end && texture->end<=ds.texelsSize)
		pixels=DS_Lz10(ds.texels+texture->start,texture->end-texture->start,&pixelBytes);
	tga[2]=2;
	tga[12]=(byte)w; tga[13]=(byte)(w>>8);
	tga[14]=(byte)h; tga[15]=(byte)(h>>8);
	tga[16]=32;
	tga[17]=0x28;
	for (y=0; y<h; ++y) for (x=0; x<w; ++x) {
		byte rgba[4]={255,255,255,255};
		byte *bgra=tga+18+(y*w+x)*4;
		if (pixels) {
			const int sx=MIN(texture->w-1,x<bw ? x : 2*bw-1-x);
			const int sy=MIN(texture->h-1,y<bh ? y : 2*bh-1-y);
			DS_DecodeTexel(texture,ds.shaders[mat->sh].pal,pixels,pixelBytes,sy*texture->w+sx,
			              (mat->variant&DS_V_CLEAR0)!=0,rgba);
		}
		bgra[0]=rgba[2]; bgra[1]=rgba[1]; bgra[2]=rgba[0]; bgra[3]=rgba[3];
	}
	Com_sprintf(path,sizeof(path),"%s.tga",name);
	FS_WriteFile(path,tga,18+w*h*4);
	FS_Printf(dsExportShaders,"%s\n{\n cull %s\n nopicmip\n { %s %s.tga %s rgbGen lightingDiffuse }\n}\n",
	          name,cull[mat->cull],(mat->variant&DS_V_REPEAT) ? "map" : "clampmap",name,stage[mat->blend]);
	dsExportMaterials[mat->sh+1][mat->variant][mat->blend][mat->cull]=qtrue;
	free(tga);
	free(pixels);
}

static int DS_ExportSurfaceSize(int vertices) {
	return sizeof(md3Surface_t)+sizeof(md3Shader_t)+vertices/3*sizeof(md3Triangle_t)+
	       vertices*(sizeof(md3St_t)+sizeof(md3XyzNormal_t));
}

static short DS_ExportNormal(const vec3_t n) {
	int lat=(int)(atan2(n[1],n[0])*(255.0/(2*M_PI)))&255;
	int lng=(int)(acos(Com_Clamp(-1,1,n[2]))*(255.0/(2*M_PI)))&255;
	return LittleShort((short)((lat<<8)|lng));
}

static qboolean DS_WriteMd3(const char *name, qboolean fitSprite) {
	const int chunk=(MIN(SHADER_MAX_VERTEXES-1,MD3_MAX_VERTS)/3)*3;
	md3Header_t header={0};
	md3Frame_t frame={0};
	vec3_t bounds[2], origin={0,0,0};
	float scale=1;
	int i, j, k, size, surfaces=0;
	fileHandle_t file;
	ClearBounds(bounds[0],bounds[1]);
	size=sizeof(header)+sizeof(frame);
	for (i=0;i<ds.numDyn;++i) {
		const dsMat_t *m=&ds.dyn[i];
		for (j=0;j<m->numVerts;++j) AddPointToBounds(m->verts[j].xyz,bounds[0],bounds[1]);
		for (j=0;j<m->numVerts;j+=chunk) {
			size+=DS_ExportSurfaceSize(MIN(chunk,m->numVerts-j));
			++surfaces;
		}
	}
	if (!surfaces || surfaces>MD3_MAX_SURFACES) return qfalse;
	if (fitSprite && bounds[1][2]-bounds[0][2]>0.01f) {
		origin[0]=(bounds[0][0]+bounds[1][0])*0.5f;
		origin[1]=(bounds[0][1]+bounds[1][1])*0.5f;
		origin[2]=bounds[0][2];
		scale=64.0f/(bounds[1][2]-bounds[0][2]);
	}
	for (k=0;k<3;++k) {
		float low=(bounds[0][k]-origin[k])*scale, high=(bounds[1][k]-origin[k])*scale;
		if (low < -511 || high > 511) return qfalse;
		frame.bounds[0][k]=LittleFloat(low);
		frame.bounds[1][k]=LittleFloat(high);
		bounds[0][k]=MAX(fabsf(low),fabsf(high));
	}
	frame.radius=LittleFloat(VectorLength(bounds[0]));
	Q_strncpyz(frame.name,"cartridge",sizeof(frame.name));
	header.ident=LittleLong(MD3_IDENT);
	header.version=LittleLong(MD3_VERSION);
	header.numFrames=LittleLong(1);
	header.numSurfaces=LittleLong(surfaces);
	header.ofsFrames=LittleLong(sizeof(header));
	header.ofsTags=header.ofsSurfaces=LittleLong(sizeof(header)+sizeof(frame));
	header.ofsEnd=LittleLong(size);
	Q_strncpyz(header.name,name,sizeof(header.name));
	file=FS_FOpenFileWrite(name);
	if (!file) return qfalse;
	FS_Write(&header,sizeof(header),file);
	FS_Write(&frame,sizeof(frame),file);
	surfaces=0;
	for (i=0;i<ds.numDyn;++i) {
		const dsMat_t *m=&ds.dyn[i];
		md3Shader_t shader={0};
		if (!m->numVerts) continue;
		DS_ExportMaterial(m,shader.name);
		for (j=0;j<m->numVerts;j+=chunk) {
			int v, vertices=MIN(chunk,m->numVerts-j);
			const polyVert_t *p=m->verts+j;
			md3Surface_t s={0};
			s.ident=LittleLong(MD3_IDENT);
			Com_sprintf(s.name,sizeof(s.name),"part%d",surfaces++);
			s.numFrames=LittleLong(1);
			s.numShaders=LittleLong(1);
			s.numTriangles=LittleLong(vertices/3);
			s.numVerts=LittleLong(vertices);
			s.ofsShaders=LittleLong(sizeof(s));
			s.ofsTriangles=LittleLong(sizeof(s)+sizeof(shader));
			s.ofsSt=LittleLong(sizeof(s)+sizeof(shader)+vertices/3*sizeof(md3Triangle_t));
			s.ofsXyzNormals=LittleLong(LittleLong(s.ofsSt)+vertices*sizeof(md3St_t));
			s.ofsEnd=LittleLong(DS_ExportSurfaceSize(vertices));
			FS_Write(&s,sizeof(s),file);
			FS_Write(&shader,sizeof(shader),file);
			for (v=0;v<vertices;v+=3) {
				md3Triangle_t tri;
				tri.indexes[0]=LittleLong(v);
				tri.indexes[1]=LittleLong(m->cull==DS_CULL_FRONT ? v+2 : v+1);
				tri.indexes[2]=LittleLong(m->cull==DS_CULL_FRONT ? v+1 : v+2);
				FS_Write(&tri,sizeof(tri),file);
			}
			for (v=0;v<vertices;++v) {
				md3St_t st={{LittleFloat(p[v].st[0]),LittleFloat(p[v].st[1])}};
				FS_Write(&st,sizeof(st),file);
			}
			for (v=0;v<vertices;v+=3) {
				vec3_t a,b,n;
				VectorSubtract(p[v+1].xyz,p[v].xyz,a);
				VectorSubtract(p[v+2].xyz,p[v].xyz,b);
				CrossProduct(b,a,n);
				if (m->cull==DS_CULL_FRONT) VectorInverse(n);
				if (!VectorNormalize(n)) VectorSet(n,0,0,1);
				for (k=0;k<3;++k) {
					int axis;
					md3XyzNormal_t xyz;
					for (axis=0;axis<3;++axis)
						xyz.xyz[axis]=LittleShort((short)lroundf((p[v+k].xyz[axis]-origin[axis])*scale*64));
					xyz.normal=DS_ExportNormal(n);
					FS_Write(&xyz,sizeof(xyz),file);
				}
			}
		}
	}
	FS_FCloseFile(file);
	return qtrue;
}

static void DS_ClearExportGeometry(void) {
	int i;
	for (i=0;i<ds.numDyn;++i) {
		free(ds.dyn[i].verts);
		Com_Memset(&ds.dyn[i],0,sizeof(ds.dyn[i]));
	}
	ds.numDyn=0;
}

static void CL_DsExportMd3_f(void) {
	const vec3_t right={1,0,0};
	byte *defs;
	int i,j,length=0, objects=0, raw=0, fit=0;
	char name[MAX_QPATH];
	if (Q_stricmp(Cvar_VariableString("fs_game"),"oeds") || !DS_LoadTextures()) return;
	dsExportShaders=FS_FOpenFileWrite("scripts/ds_models.shader");
	if (!dsExportShaders) return;
	defs=DS_LoadFile("entities.bin",&length);
	Com_Memset(dsExportMaterials,0,sizeof(dsExportMaterials));
	dsModelExport=calloc(ds.numModels,sizeof(*dsModelExport));
	if (!dsModelExport) {
		free(defs);
		FS_FCloseFile(dsExportShaders);
		return;
	}
	for (i=0;i<ds.numShaders;++i) {
		const dsShader_t *sh=&ds.shaders[i];
		const int tile=sh->key>>4, frame=sh->key&15;
		const char *type=tile>=0x101 ? "architecture" : "props";
		dsSprite_t sprite={0};
		if (!sh->progLen || tile>0x200 || tile==0x100) continue;
		for (j=2; defs && j+16<=length; j+=16) if (DS_U16(defs+j)==(unsigned)tile) {
			if (defs[j+12]==2) type="monsters";
			else if (defs[j+12]==3) type="npc";
			else if (defs[j+12]==6) type="items";
			break;
		}
		DS_ClearExportGeometry();
		dsExportUsedModel=qfalse;
		sprite.info=DS_ModelSpriteInfo(tile)|(frame<<8);
		sprite.scale=64;
		sprite.z=32;
		DS_DrawSprite(&sprite,0,right,qtrue);
		if (!dsExportUsedModel) continue;
		Com_sprintf(name,sizeof(name),"models/%s/ds_%03x_%d.md3",type,tile,frame);
		if (DS_WriteMd3(name,qfalse)) {
			++objects;
			Com_Printf("DS MD3 %03x %d %s\n",tile,frame,name);
			if (frame==0) {
				Com_sprintf(name,sizeof(name),"models/%s/ds_%03x_fit.md3",type,tile);
				fit+=DS_WriteMd3(name,qtrue);
			}
		}
	}
	for (i=0;i<ds.numModels;++i) {
		dsRun_t run={0};
		dsPool_t pool={ds.dyn,&ds.numDyn,DS_MAX_DYN};
		if (ds.modelOfs[i]>=ds.modelOfs[i+1] || ds.modelOfs[i+1]>ds.modelsSize) continue;
		DS_ClearExportGeometry();
		run.pool=&pool;
		run.fixedSh=dsModelExport[i].used ? dsModelExport[i].shader : -1;
		run.fixedParam=dsModelExport[i].param;
		run.alpha=31;
		run.cull=DS_CULL_NONE;
		run.color[0]=run.color[1]=run.color[2]=255;
		DS_MatIdentity(run.m);
		DS_RunList(ds.models+ds.modelOfs[i],ds.modelOfs[i+1]-ds.modelOfs[i],&run);
		Com_sprintf(name,sizeof(name),"models/mesh/ds_mesh%02d.md3",i);
		raw+=DS_WriteMd3(name,qfalse);
	}
	DS_ClearExportGeometry();
	free(dsModelExport);
	dsModelExport=NULL;
	free(defs);
	FS_FCloseFile(dsExportShaders);
	Com_Printf("DS MD3 export: %d/%d meshes, %d assembled models, %d sprite-fit models\n",
	           raw,ds.numModels,objects,fit);
}
