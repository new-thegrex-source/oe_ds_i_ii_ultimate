// d3d12_ui.cpp
//

#include "d3d12_local.h"
#include "nv_helpers_dx12/BottomLevelASGenerator.h"
#include "nv_helpers_dx12/TopLevelASGenerator.h"
#include <vector>

#define MAX_LOADED_TEXTURES 10000
#define MAX_UI_PASSES		500

// idCVar r_uiVertexBufferSize("r_uiVertexBufferSize", "10000", CVAR_INTEGER | CVAR_ROM, "size of the vertex buffer for the UI");
const int r_uiVertexBufferSize = 256000;

struct glTexture_t
{
	int			width;
	int			height;
	tr_texture* texture;

	glTexture_t()
	{
		width	= -1;
		height	= -1;
		texture = NULL;
	}
};

glTexture_t		   textures[MAX_LOADED_TEXTURES];
float			   canvas_x = 0;
float			   canvas_y = 0;

tr_shader_program* simple_ui_shader;
tr_buffer*		   simple_ui_vertex_buffer;

//
// uiVertex_t
//
struct uiVertex_t
{
	vec4_t xyz;
	vec3_t st; /* (s/w, t/w, 1/w) - perspective-correct when w varies */
	vec4_t color; /* rgb = modulate, a = alphaTest threshold */
    vec3_t reliefView; /* xy = parallax shift or PBR view direction, z = depth test plus material mode */
    vec2_t skyUV;
};

uiVertex_t* uiVertexPool;
int			currentUIVertex = 0;

struct uiRenderPass_t
{
    bool additive = false;
	int				   startVertex;
	int				   numVertexes;
	tr_texture*		   texture;
	tr_descriptor_set* descriptorset;
	tr_pipeline*	   pipeline;
};

std::vector<uiRenderPass_t> uiRenderPasses;

tr_sampler*					m_sampler;
static tr_sampler*					m_samplerClamp;

tr_pipeline*				simple_ui_pipeline[MAX_UI_PASSES];
static tr_pipeline* additivePipeline;
tr_descriptor_set*			simple_ui_desc_set[MAX_UI_PASSES];

int							numUsedRenderPasses = 0;

tr_buffer*					ui_uniform_buffer;

/*
==============
GL_InitUI
==============
*/
void						GL_InitUI()
{
	byte* shaderFileBuffer;
	int	  shaderFileLen;

	currentUIVertex = 0;

	// Load the UI shader.
	shaderFileLen = FS_ReadFile( "shaders/ui/simple_ui.hlsl", ( void** )&shaderFileBuffer );
	if( shaderFileLen <= 0 || shaderFileBuffer == NULL )
	{
		Com_Error( ERR_FATAL, "Failed to load UI shader!\n" );
		return;
	}

	// Compile the UI shader.
	tr_create_shader_program( renderer, shaderFileLen, shaderFileBuffer, "VSMain", shaderFileLen, shaderFileBuffer, "PSMain", &simple_ui_shader );
	if( simple_ui_shader == NULL )
	{
		Com_Error( ERR_FATAL, "Failed to compile the UI shader!\n" );
		return;
	}

	tr_create_sampler( renderer, &m_sampler );

	// Create our descriptor set.
	tr_descriptor descriptors[5];
    extern tr_texture* modelDepthTexture;
	memset( descriptors, 0, sizeof( descriptors ) );
	descriptors[0].type			 = tr_descriptor_type_uniform_buffer_cbv;
	descriptors[0].count		 = 1;
	descriptors[0].binding		 = 0;
	descriptors[0].shader_stages = tr_shader_stage_vert;
	descriptors[1].type			 = tr_descriptor_type_texture_srv;
	descriptors[1].count		 = 1;
	descriptors[1].binding		 = 1;
	descriptors[1].shader_stages = tr_shader_stage_frag;
	descriptors[2].type			 = tr_descriptor_type_sampler;
	descriptors[2].count		 = 1;
	descriptors[2].binding		 = 2;
	descriptors[2].shader_stages = tr_shader_stage_frag;
    descriptors[3].type = tr_descriptor_type_texture_srv;
    descriptors[3].count = 1;
    descriptors[3].binding = 3;
    descriptors[3].shader_stages = tr_shader_stage_frag;
    descriptors[4].type = tr_descriptor_type_texture_srv;
    descriptors[4].count = 1;
    descriptors[4].binding = 4;
    descriptors[4].shader_stages = tr_shader_stage_frag;

	for( int i = 0; i < MAX_UI_PASSES; i++ )
	{
		tr_create_descriptor_set(renderer,5,&descriptors[0],&simple_ui_desc_set[i]);
        simple_ui_desc_set[i]->descriptors[3].textures[0] = modelDepthTexture;
        simple_ui_desc_set[i]->descriptors[4].textures[0] = spriteSkyTexture;

		tr_vertex_layout vertex_layout		   = {};
		vertex_layout.attrib_count = 5;
		vertex_layout.attribs[0].semantic	   = tr_semantic_position;
		vertex_layout.attribs[0].format		   = tr_format_r32g32b32a32_float;
		vertex_layout.attribs[0].binding	   = 0;
		vertex_layout.attribs[0].location	   = 0;
		vertex_layout.attribs[0].offset		   = 0;
		vertex_layout.attribs[1].semantic	   = tr_semantic_texcoord0;
		vertex_layout.attribs[1].format		   = tr_format_r32g32b32_float;
		vertex_layout.attribs[1].binding	   = 0;
		vertex_layout.attribs[1].location	   = 1;
		vertex_layout.attribs[1].offset		   = tr_util_format_stride( tr_format_r32g32b32a32_float );
		vertex_layout.attribs[2].semantic	   = tr_semantic_color;
		vertex_layout.attribs[2].format		   = tr_format_r32g32b32a32_float;
		vertex_layout.attribs[2].binding	   = 0;
		vertex_layout.attribs[2].location	   = 1;
		vertex_layout.attribs[2].offset		   = vertex_layout.attribs[1].offset + tr_util_format_stride( tr_format_r32g32b32_float );
		vertex_layout.attribs[3].semantic = tr_semantic_texcoord1;
        vertex_layout.attribs[3].format = tr_format_r32g32b32_float;
        vertex_layout.attribs[3].binding = 0;
        vertex_layout.attribs[3].location = 3;
        vertex_layout.attribs[3].offset = offsetof(uiVertex_t, reliefView);
        vertex_layout.attribs[4].semantic = tr_semantic_texcoord2;
        vertex_layout.attribs[4].format = tr_format_r32g32_float;
        vertex_layout.attribs[4].binding = 0;
        vertex_layout.attribs[4].location = 4;
        vertex_layout.attribs[4].offset = offsetof(uiVertex_t, skyUV);
        tr_pipeline_settings pipeline_settings = { tr_primitive_topo_tri_list };
		pipeline_settings.alphaBlend		   = true;
		tr_create_pipeline( renderer, simple_ui_shader, &vertex_layout, simple_ui_desc_set[i], uiRenderTarget, &pipeline_settings, &simple_ui_pipeline[i] );
        if (i == 0) {
            pipeline_settings.additiveBlend = true;
            tr_create_pipeline(renderer,simple_ui_shader,&vertex_layout,simple_ui_desc_set[i],uiRenderTarget,&pipeline_settings,&additivePipeline);
        }
	}

	tr_create_vertex_buffer( renderer, r_uiVertexBufferSize * sizeof( uiVertex_t ), true, sizeof( uiVertex_t ), &simple_ui_vertex_buffer );

	// Project sprites while the GPU still reads the previous frame. Only
    // publish vertices to the mapped upload buffer after the frame fence.
    static uiVertex_t staging[r_uiVertexBufferSize];
    uiVertexPool = staging;

	tr_create_uniform_buffer( renderer, 16 * sizeof( float ), true, &ui_uniform_buffer );

	// uiRenderPasses.SetGranularity(1000);

	FS_FreeFile( shaderFileBuffer );

	// Setup the UI matrixes.
	{
		float projectionMatrix[16] = {};
		// float modelViewMatrix[16] = { };

		projectionMatrix[0]	 = 2.0f / ( float )glConfig.vidWidth;
		projectionMatrix[5]	 = -2.0f / ( float )glConfig.vidHeight;
		projectionMatrix[10] = -2.0f / 1.0f;
		projectionMatrix[12] = -1.0f;
		projectionMatrix[13] = 1.0f;
		projectionMatrix[14] = -1.0f;
		projectionMatrix[15] = 1.0f;

		memcpy( ui_uniform_buffer->cpu_mapped_address, &projectionMatrix, sizeof( projectionMatrix ) );
	}
}

/*
==============
GL_SetUICanvas
==============
*/
void GL_SetUICanvas( float x, float y, float width, float height )
{
	canvas_x = x;
	canvas_y = y;
}

/*
===============
GL_Upload32
===============
*/
void GL_RenderUISurface( int numIndexes, drawVert_t* verts, int* indexes, const shader_t* material, vec4_t color )
{
	uiRenderPass_t		 pass;

	const shaderStage_t* stage = material->stages[0];
	if( stage == NULL )
	{
		return;
	}
	if( stage->bundle[0].image == NULL )
	{
		return;
	}

	if( numUsedRenderPasses >= MAX_UI_PASSES )
	{
		return;
	}

	// if (currentUIVertex + tri->numIndexes >= r_uiVertexBufferSize.GetInteger()) {
	//	return;
	// }

	pass.startVertex = currentUIVertex;
	pass.numVertexes = numIndexes;

	for( int i = 0; i < numIndexes; i++ )
	{
		int triIndex							   = indexes[i];
		uiVertexPool[currentUIVertex + i].xyz[0]   = verts[triIndex].xyz[0];
		uiVertexPool[currentUIVertex + i].xyz[1]   = verts[triIndex].xyz[1];
		uiVertexPool[currentUIVertex + i].xyz[2]   = verts[triIndex].xyz[2];
		uiVertexPool[currentUIVertex + i].xyz[3]   = 1;
		uiVertexPool[currentUIVertex + i].st[0]	   = verts[triIndex].st[0];
		uiVertexPool[currentUIVertex + i].st[1]	   = verts[triIndex].st[1];
		uiVertexPool[currentUIVertex + i].st[2]	   = 1;
		uiVertexPool[currentUIVertex + i].color[0] = color[0];
		uiVertexPool[currentUIVertex + i].color[1] = color[1];
		uiVertexPool[currentUIVertex + i].color[2] = color[2];
		uiVertexPool[currentUIVertex + i].color[3] = 0.0f;
        VectorClear(uiVertexPool[currentUIVertex + i].reliefView);
        uiVertexPool[currentUIVertex + i].skyUV[0] = uiVertexPool[currentUIVertex + i].skyUV[1] = 0;
	}
	int texNum	 = stage->bundle[0].image[0]->texnum;
	pass.texture = textures[texNum].texture;

	for( int i = 0; i < uiRenderPasses.size(); i++ )
	{
		if( uiRenderPasses[i].texture == pass.texture && uiRenderPasses[i].additive == pass.additive )
		{
			pass.descriptorset									  = uiRenderPasses[i].descriptorset;
			pass.descriptorset->descriptors[0].uniform_buffers[0] = ui_uniform_buffer;
			pass.descriptorset->descriptors[1].textures[0]		  = uiRenderPasses[i].descriptorset->descriptors[1].textures[0];
			pass.descriptorset->descriptors[2].samplers[0]		  = uiRenderPasses[i].descriptorset->descriptors[2].samplers[0];
			pass.pipeline										  = uiRenderPasses[i].pipeline;

			uiRenderPasses.push_back( pass );
			currentUIVertex += numIndexes;
			return;
		}
	}

	pass.descriptorset									  = simple_ui_desc_set[numUsedRenderPasses];
	pass.descriptorset->descriptors[0].uniform_buffers[0] = ui_uniform_buffer;
	pass.descriptorset->descriptors[1].textures[0]		  = pass.texture;
	pass.descriptorset->descriptors[2].samplers[0]		  = m_sampler;
	pass.pipeline										  = simple_ui_pipeline[numUsedRenderPasses];

	numUsedRenderPasses++;

	uiRenderPasses.push_back( pass );

	currentUIVertex += numIndexes;
}

/*
===============
GL_UpdateUI
===============
*/
void GL_UpdateUI()
{
    if (currentUIVertex)
        memcpy(simple_ui_vertex_buffer->cpu_mapped_address, uiVertexPool, currentUIVertex * sizeof(uiVertex_t));
    for (int i = 0; i < numUsedRenderPasses; ++i)
        tr_update_descriptor_set(renderer, simple_ui_desc_set[i]);
}

/*
===============
GL_RenderUI
===============
*/
void GL_RenderUI( ID3D12GraphicsCommandList4* cmdList, ID3D12CommandAllocator* commandAllocator )
{
	tr_cmd		cmd	 = {};
	tr_cmd_pool pool = {};

	pool.dx_cmd_alloc = commandAllocator;
	pool.renderer	  = renderer;
	cmd.cmd_pool	  = &pool;
	cmd.dx_cmd_list	  = cmdList;

	tr_cmd_bind_vertex_buffers( &cmd, 1, &simple_ui_vertex_buffer );

	// tr_cmd_render_target_transition(&cmd, uiRenderTarget, tr_texture_usage_sampled_image, tr_texture_usage_color_attachment);
	tr_internal_dx_cmd_image_transition( &cmd, uiRenderTarget->color_attachments[0], tr_texture_usage_sampled_image, tr_texture_usage_color_attachment );
	tr_cmd_begin_render( &cmd, uiRenderTarget );
	tr_clear_value color_clear_value = { 0.0f, 0.0f, 0.0f, 0.0f };
	tr_cmd_clear_color_attachment( &cmd, 0, &color_clear_value );

	for( int i = 0; i < uiRenderPasses.size(); i++ )
	{
		tr_cmd_bind_pipeline( &cmd, uiRenderPasses[i].pipeline );
		tr_cmd_bind_descriptor_sets( &cmd, uiRenderPasses[i].pipeline, uiRenderPasses[i].descriptorset );
		tr_cmd_draw( &cmd, uiRenderPasses[i].numVertexes, uiRenderPasses[i].startVertex );
	}
	tr_cmd_end_render( &cmd );
	// tr_cmd_render_target_transition(&cmd, uiRenderTarget, tr_texture_usage_color_attachment, tr_texture_usage_sampled_image);
	tr_internal_dx_cmd_image_transition( &cmd, uiRenderTarget->color_attachments[0], tr_texture_usage_color_attachment, tr_texture_usage_sampled_image );

	uiRenderPasses.clear();
	currentUIVertex = 0;

	numUsedRenderPasses = 0;
}

/*
===============
GL_GetUITexture

Returns the D3D12 texture behind a raw-image texture id (see GL_Upload32),
or NULL if it has not been created yet.
===============
*/
tr_texture* GL_GetUITexture( int textureId )
{
	if( textureId <= 0 || textureId >= MAX_LOADED_TEXTURES )
	{
		return NULL;
	}
	return textures[textureId].texture;
}

/*
===============
GL_AddUITexturedQuad

Appends a screen-space textured quad (two triangles) to the UI pass list
without going through shader_t/material. Used by the client's raw images
(phone screen, console font, HUD overlays) drawn with re.DrawStretchPic.
===============
*/
void GL_AddUITexturedQuad( float x, float y, float w, float h,
	float s1, float t1, float s2, float t2,
	tr_texture* texture, const float* color )
{
	if( renderer == NULL || texture == NULL || uiVertexPool == NULL || numUsedRenderPasses >= MAX_UI_PASSES )
	{
		return;
	}
	if( currentUIVertex + 6 > r_uiVertexBufferSize )
	{
		return;
	}

	uiRenderPass_t pass;
	pass.startVertex  = currentUIVertex;
	pass.numVertexes  = 6;
	pass.texture	  = texture;
	pass.descriptorset = NULL;
	pass.pipeline	  = NULL;

	const float xs[4] = { x, x + w, x + w, x };
	const float ys[4] = { y, y, y + h, y + h };
	const float ss[4] = { s1, s2, s2, s1 };
	const float ts[4] = { t1, t1, t2, t2 };
	static const int order[6] = { 0, 1, 2, 0, 2, 3 };

	for( int i = 0; i < 6; i++ )
	{
		int			k = order[i];
		uiVertex_t* v = &uiVertexPool[currentUIVertex + i];
		VectorClear(v->reliefView);
		v->skyUV[0] = v->skyUV[1] = 0;
		v->xyz[0]	  = xs[k];
		v->xyz[1]	  = ys[k];
		v->xyz[2]	  = 0;
		v->xyz[3]	  = 1;
		v->st[0]	  = ss[k];
		v->st[1]	  = ts[k];
		v->st[2]	  = 1;
		v->color[0]	  = color ? color[0] : 1.0f;
		v->color[1]	  = color ? color[1] : 1.0f;
		v->color[2]	  = color ? color[2] : 1.0f;
		v->color[3]	  = color ? -1.0f-color[3] : 0.0f;
	}

	for( int i = 0; i < (int)uiRenderPasses.size(); i++ )
	{
		if( uiRenderPasses[i].texture == pass.texture && uiRenderPasses[i].additive == pass.additive )
		{
			pass.descriptorset = uiRenderPasses[i].descriptorset;
			pass.pipeline	   = uiRenderPasses[i].pipeline;
			uiRenderPasses.push_back( pass );
			currentUIVertex += 6;
			return;
		}
	}

	pass.descriptorset									  = simple_ui_desc_set[numUsedRenderPasses];
	pass.descriptorset->descriptors[0].uniform_buffers[0] = ui_uniform_buffer;
	pass.descriptorset->descriptors[1].textures[0]		  = pass.texture;
	pass.descriptorset->descriptors[2].samplers[0]		  = m_sampler;
	pass.pipeline										  = simple_ui_pipeline[numUsedRenderPasses];

	numUsedRenderPasses++;

	uiRenderPasses.push_back( pass );

	currentUIVertex += 6;
}

/* Append N screen-space triangles (3*N verts) to the UI pass. Used to rasterize
 * CL_Hw/OE AddPolyToScene polys in DXR when a full 3D pipeline is unavailable. */
void GL_AddUITriangles(int numVerts, const DxrtProjectedVertex* vertices, tr_texture* texture, float alphaTest, bool clamp, bool additive, const float* lightUV, const float* viewUV, bool testModelDepth, bool pbr, bool emissive, int zone)
{
	(void)clamp; /* global sampler is WRAP (tinydx default); clampMap refinement TODO */
	if( renderer == NULL || texture == NULL || uiVertexPool == NULL || numVerts < 3 ) return;
	int useVerts = ( numVerts / 3 ) * 3;
	if( currentUIVertex + useVerts > r_uiVertexBufferSize ) return;

	uiRenderPass_t pass;
    pass.additive = additive;
	pass.startVertex  = currentUIVertex;
	pass.numVertexes  = useVerts;
	pass.texture	  = texture;
	pass.descriptorset = NULL;
    pass.pipeline = NULL;
    for (const auto& existing : uiRenderPasses) {
        if (existing.texture == texture && existing.additive == additive) {
            pass.descriptorset = existing.descriptorset;
            pass.pipeline = existing.pipeline;
            break;
        }
    }
    if (!pass.descriptorset && numUsedRenderPasses >= MAX_UI_PASSES) return;

    for( int i = 0; i < useVerts; i++ )
	{
		const auto& s = vertices[i];
		uiVertex_t* v = &uiVertexPool[currentUIVertex + i];
		float tx = s.depth > 1e-4f ? s.depth : 1.0f;
		float invw = 1.0f / tx;
		v->xyz[0] = s.x; v->xyz[1] = s.y; v->xyz[2] = 0; v->xyz[3] = 1.0f;
		v->st[0] = s.s * invw; v->st[1] = s.t * invw; v->st[2] = lightUV ? -invw : invw;
		v->skyUV[0] = s.skyUV[0] * invw; v->skyUV[1] = s.skyUV[1] * invw;
        v->reliefView[0] = viewUV[0];
        v->reliefView[1] = viewUV[1];
        v->reliefView[2] = (testModelDepth ? 1.f : 0.f) + (pbr ? 2.f : 0.f) + (emissive ? 4.f : 0.f) + 8.f * zone;
        if (lightUV) { v->xyz[2] = lightUV[0]; v->xyz[3] = lightUV[1]; }
		v->color[0] = s.r; v->color[1] = s.g; v->color[2] = s.b;
		v->color[3] = alphaTest > 0 ? alphaTest : -1.0f - s.opacity;
	}

	if (pass.descriptorset) {
		uiRenderPasses.push_back(pass);
		currentUIVertex += useVerts;
		return;
	}

	pass.descriptorset									  = simple_ui_desc_set[numUsedRenderPasses];
	pass.descriptorset->descriptors[0].uniform_buffers[0] = ui_uniform_buffer;
	pass.descriptorset->descriptors[1].textures[0]		  = pass.texture;
	pass.descriptorset->descriptors[2].samplers[0]		  = m_sampler;
	pass.pipeline										  = additive ? additivePipeline : simple_ui_pipeline[numUsedRenderPasses];
	numUsedRenderPasses++;
	uiRenderPasses.push_back( pass );
	currentUIVertex += useVerts;
}

/*
===============
GL_Upload32
===============
*/
void GL_Upload32( int textureId, unsigned* data, int width, int height, int mipmap, int alpha )
{
	if( renderer == NULL || textureId <= 0 || textureId >= MAX_LOADED_TEXTURES )
	{
		return;
	}

	textures[textureId].width  = width;
	textures[textureId].height = height;

	if( textures[textureId].texture != NULL &&
		( textures[textureId].texture->width != ( uint32_t )width ||
			textures[textureId].texture->height != ( uint32_t )height ) )
	{
		tr_destroy_texture( renderer, textures[textureId].texture );
		textures[textureId].texture = NULL;
	}

	if( textures[textureId].texture == NULL )
	{
		tr_create_texture_2d(
			renderer, width, height, tr_sample_count_1, tr_format_r8g8b8a8_unorm, 1, NULL, false, tr_texture_usage_sampled_image | tr_texture_usage_storage_image, &textures[textureId].texture );
	}

	tr_util_update_texture_uint8( renderer->graphics_queue, width, height, width * 4, ( byte* )data, 4, textures[textureId].texture, NULL, NULL );
}

struct DXRT_RawUpload {
	std::vector<byte> pixels;
	ComPtr<ID3D12Resource> staging;
	UINT64 capacity = 0;
	UINT firstRow = 0, endRow = 0; // Pending half-open row interval.
};

static std::unordered_map<int, DXRT_RawUpload> dxrtRawUploads;
static std::vector<tr_texture*> dxrtRawRetired, dxrtRawInFlight;

static void GL_QueueRawUpload(int id, const byte* data, int width, int height)
{
	auto& slot = textures[id];
	if (slot.texture && (slot.width != width || slot.height != height)) {
		dxrtRawRetired.push_back(slot.texture);
		slot.texture = nullptr;
	}
	const bool created = !slot.texture;
	slot.width = width;
	slot.height = height;
	if (created)
		tr_create_texture_2d(renderer, width, height, tr_sample_count_1,
			tr_format_r8g8b8a8_unorm, 1, nullptr, false,
			tr_texture_usage_sampled_image | tr_texture_usage_storage_image, &slot.texture);
	auto& upload = dxrtRawUploads[id];
    // The full-resolution phone overlay is submitted even when only a HUD
    // counter changes. Keep the CPU copy and upload just the changed rows.
    const size_t pitch = size_t(width) * 4;
    if (created || upload.pixels.size() != pitch * height) {
        upload.pixels.assign(data, data + pitch * height);
        upload.firstRow = 0;
        upload.endRow = height;
        return;
    }
    UINT first = 0, end = height;
    auto sameRow = [&](UINT y) {
        return !memcmp(upload.pixels.data() + pitch*y, data + pitch*y, pitch);
    };
    while (first < end && sameRow(first)) ++first;
    if (first == end) return;
    while (end > first + 1 && sameRow(end-1)) --end;
    memcpy(upload.pixels.data() + pitch*first, data + pitch*first, pitch*(end-first));
    upload.firstRow = upload.endRow ? (std::min)(upload.firstRow, first) : first;
    upload.endRow = (std::max)(upload.endRow, end);
}

static void GL_RetireRawUploads()
{
	for (auto* texture : dxrtRawInFlight) tr_destroy_texture(renderer, texture);
	dxrtRawInFlight.clear();
}

static void GL_FlushRawUploads()
{
	const auto sampled = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
	for (auto& [id, upload] : dxrtRawUploads) {
		if (!upload.endRow) continue;
		auto* target = textures[id].texture->dx_resource;
		const auto desc = target->GetDesc();
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout = {};
		UINT64 bytes = 0;
		m_device->GetCopyableFootprints(&desc, 0, 1, 0, &layout, nullptr, nullptr, &bytes);
		if (bytes > upload.capacity) {
			ThrowIfFailed(m_device->CreateCommittedResource(
				&CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD), D3D12_HEAP_FLAG_NONE,
				&CD3DX12_RESOURCE_DESC::Buffer(bytes), D3D12_RESOURCE_STATE_GENERIC_READ,
				nullptr, IID_PPV_ARGS(upload.staging.ReleaseAndGetAddressOf())));
			upload.capacity = bytes;
		}
        const size_t pitch = size_t(textures[id].width) * 4;
        const size_t stride = layout.Footprint.RowPitch;
        const D3D12_RANGE noRead{};
        byte* dst = nullptr;
        ThrowIfFailed(upload.staging->Map(0, &noRead, reinterpret_cast<void**>(&dst)));
        const auto first = upload.firstRow, end = upload.endRow;
        dst += layout.Offset;
        if (pitch == stride)
            memcpy(dst + pitch*first, upload.pixels.data() + pitch*first, pitch*(end-first));
        else for (UINT y = first; y < end; ++y)
            memcpy(dst + stride*y, upload.pixels.data() + pitch*y, pitch);
        const D3D12_RANGE written{layout.Offset + stride*first, layout.Offset + stride*(end-1) + pitch};
        upload.staging->Unmap(0, &written);
        const CD3DX12_TEXTURE_COPY_LOCATION src(upload.staging.Get(), layout), dest(target, 0);
        const D3D12_BOX box{0, first, 0, layout.Footprint.Width, end, 1};
		m_commandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(
			target, sampled, D3D12_RESOURCE_STATE_COPY_DEST));
		m_commandList->CopyTextureRegion(&dest, 0, first, 0, &src, &box);
		m_commandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(
			target, D3D12_RESOURCE_STATE_COPY_DEST, sampled));
		upload.endRow = 0;
	}
	dxrtRawInFlight.swap(dxrtRawRetired);
}

static void GL_ShutdownRawUploads()
{
	GL_RetireRawUploads();
	for (auto* texture : dxrtRawRetired) tr_destroy_texture(renderer, texture);
	dxrtRawRetired.clear();
	dxrtRawUploads.clear();
}
