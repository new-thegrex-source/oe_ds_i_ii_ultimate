// d3d12_raytrace_mega.cpp
//

#include "d3d12_local.h"
#include "ImagePacker.h"

struct MegaTexture_t
{
	ComPtr<ID3D12Resource> textureUploadHeap;
	ComPtr<ID3D12Resource> texture2D;
};

MegaTexture_t						megaTexture;
MegaTexture_t						megaTextureNormal;

const int							r_megaTextureSize = 16384;

extern ComPtr<ID3D12DescriptorHeap> m_srvUavHeap;

iceMegaTexture*						diffuseMegaTexture = NULL;
static std::unordered_set<std::string> s_worldTextureAttempts;

void GL_ShutdownMegaTextures()
{
	s_worldTextureAttempts.clear();
	megaTexture = {};
	megaTextureNormal = {};
	delete diffuseMegaTexture;
	diffuseMegaTexture = nullptr;
}

void GL_InitMegaTextures()
{
	GL_ShutdownMegaTextures();
	diffuseMegaTexture = new iceMegaTexture();
	diffuseMegaTexture->InitTexture();

}

void GL_RegisterTexture( const char* texturePath, int width, int height, byte* data )
{
	if( diffuseMegaTexture == NULL )
	{
		return;
	}

	diffuseMegaTexture->RegisterTexture( texturePath, width, height, data );
}

static void DXRT_LoadAtlas(MegaTexture_t& atlas, iceMegaTexture* tiles,
	D3D12_CPU_DESCRIPTOR_HANDLE srv)
{
	if (!atlas.texture2D) {
		int width = 1, height = 1;
		if (tiles) tiles->GetUsedSize(width, height);
		const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R8G8B8A8_UNORM, width, height, 1, 1);
		ThrowIfFailed(m_device->CreateCommittedResource(
			&CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT), D3D12_HEAP_FLAG_NONE,
			&desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&atlas.texture2D)));

		D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout = {};
		UINT64 uploadSize = 0;
		m_device->GetCopyableFootprints(&desc, 0, 1, 0, &layout, nullptr, nullptr, &uploadSize);
		ThrowIfFailed(m_device->CreateCommittedResource(
			&CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD), D3D12_HEAP_FLAG_NONE,
			&CD3DX12_RESOURCE_DESC::Buffer(uploadSize), D3D12_RESOURCE_STATE_GENERIC_READ,
			nullptr, IID_PPV_ARGS(&atlas.textureUploadHeap)));

		void* mapped = nullptr;
		const D3D12_RANGE noRead = {0, 0};
		ThrowIfFailed(atlas.textureUploadHeap->Map(0, &noRead, &mapped));
		byte* pixels = static_cast<byte*>(mapped) + layout.Offset;
		if (tiles)
			tiles->BuildMegaTexture(pixels, layout.Footprint.RowPitch, height);
		else
			memset(pixels, 0, 4);
		atlas.textureUploadHeap->Unmap(0, nullptr);

		const CD3DX12_TEXTURE_COPY_LOCATION dst(atlas.texture2D.Get(), 0u);
		const CD3DX12_TEXTURE_COPY_LOCATION src(atlas.textureUploadHeap.Get(), layout);
		m_commandList->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
		m_commandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(
			atlas.texture2D.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
			D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));
	}
	m_device->CreateShaderResourceView(atlas.texture2D.Get(), nullptr, srv);
}

void GL_LoadMegaTexture(D3D12_CPU_DESCRIPTOR_HANDLE& srv)
{
	DXRT_LoadAtlas(megaTexture, diffuseMegaTexture, srv);
}

void GL_LoadMegaNormalTexture(D3D12_CPU_DESCRIPTOR_HANDLE& srv)
{
	// World normals share the diffuse atlas. Keep t5 bound to a black texel.
	DXRT_LoadAtlas(megaTextureNormal, nullptr, srv);
}

static void DXRT_RetireAtlasUploads()
{
	megaTexture.textureUploadHeap.Reset();
	megaTextureNormal.textureUploadHeap.Reset();
}

/*
==============
GL_FindMegaTile
==============
*/
void GL_FindMegaTile( const char* name, float& x, float& y, float& width, float& height )
{
	if( diffuseMegaTexture == NULL )
	{
		return;
	}

	diffuseMegaTexture->FindMegaTile( name, x, y, width, height );
}
/*
==============
GL_FindMegaTile
==============
*/
void GL_FindMegaTile( const char* name, float* x, float* y, float* width, float* height )
{
	float _x, _y, _width, _height;
	if( diffuseMegaTexture == NULL )
	{
		return;
	}

	diffuseMegaTexture->FindMegaTile( name, _x, _y, _width, _height );

	*x		= _x;
	*y		= _y;
	*width	= _width;
	*height = _height;
}

/*
=====================
iceMegaTexture::iceMegaTexture
=====================
*/
iceMegaTexture::iceMegaTexture()
{
	isRegistered	  = false;
	imagePacker		  = NULL;
}
/*
=====================
iceMegaTexture::iceMegaTexture
=====================
*/
iceMegaTexture::~iceMegaTexture()
{
	for( int i = 0; i < megaEntries.size(); i++ )
	{
		delete[] megaEntries[i].data_copy;
		megaEntries[i].data_copy = NULL;
	}
	megaEntries.clear();


	if( imagePacker != NULL )
	{
		delete imagePacker;
	}
}

/*
=======================
iceMegaTexture::InitTexture
=======================
*/
void iceMegaTexture::InitTexture()
{
	int megaSize = r_megaTextureSize;

	Com_Printf( "Init MegaTexture %dx%d\n", megaSize, megaSize );
	imagePacker = new idImagePacker( megaSize, megaSize );

}

/*
=======================
iceMegaTexture::RegisterTexture
=======================
*/
void iceMegaTexture::RegisterTexture( const char* texturePath, int width, int height, byte* data )
{
	if( isRegistered )
	{
		Com_Printf( "iceMegaTexture::RegisterTexture: %s trying to be registered outside of registration!\n", texturePath );
		return;
	}

	// Check to see if this entry is already registered.
	for( int i = 0; i < megaEntries.size(); i++ )
	{
		if( !strcmp( megaEntries[i].texturePath, texturePath ) )
		{
			return;
		}
	}

	// common->Printf("RegisterTexture: %s\n", texturePath);

	// Late wall models on crowded city maps also need a diffuse tile.
	// Never resize atlases with fixed subrects (sky).
	idSubImage subImage = imagePacker->PackImage(width, height, false);
	const int originalWidth = width, originalHeight = height;
	const char wallPrefix[] = "Textures/WTEXELS_HD/WALL";
	const bool canShrink = strstr(texturePath, "_norm.") != nullptr ||
		_strnicmp(texturePath, wallPrefix, sizeof(wallPrefix)-1) == 0;
	std::vector<byte> mip;
	while (subImage.width != width || subImage.height != height) {
		if (!canShrink || width < 256 || height < 256) {
			Com_Printf("DXRT: texture atlas full, cannot place %s (%dx%d)\n", texturePath, originalWidth, originalHeight);
			return;
		}
		const int stride = width * 4;
		width /= 2;
		height /= 2;
		if (mip.empty()) mip.resize(size_t(width) * height * 4);
		// Subsequent reductions may overwrite already-read rows in place.
		for (int y = 0; y < height; ++y) {
			const byte* src = data + y * 2 * stride;
			byte* dst = mip.data() + y * width * 4;
			for (int x = 0; x < width; ++x, src += 8, dst += 4)
				for (int c = 0; c < 4; ++c)
					dst[c] = (src[c] + src[c+4] + src[stride+c] + src[stride+c+4] + 2) / 4;
		}
		data = mip.data();
		subImage = imagePacker->PackImage(width, height, false);
	}
	if (!mip.empty()) Com_Printf("DXRT: atlas mip %s %dx%d\n", texturePath, width, height);

	// Check to make sure we don't have any megaEntries
	iceMegaEntry newEntry;
	strncpy_s(newEntry.texturePath, texturePath, _TRUNCATE);
	newEntry.width	   = width;
	newEntry.height	   = height;
	newEntry.x		   = subImage.x;
	newEntry.y		   = subImage.y;
	newEntry.data_copy = new byte[width * height * 4];
	memcpy( newEntry.data_copy, data, width * height * 4 );

	megaEntries.push_back( newEntry );
}

/*
=======================
iceMegaTexture::BuildMegaTexture
=======================
*/
void iceMegaTexture::GetUsedSize(int& width, int& height) const
{
	width = height = 1;
	for (const auto& entry : megaEntries) {
		width = (std::max)(width, entry.x + entry.width);
		height = (std::max)(height, entry.y + entry.height);
	}
	// Align RGBA rows to the D3D12 texture upload pitch. Shaders address
	// the atlas by texel, so trimming unused edges preserves tile coordinates.
	width = (width + 63) & ~63;
}

void iceMegaTexture::BuildMegaTexture(byte* dest, size_t rowPitch, unsigned height)
{
	const Uint64 start = SDL_GetPerformanceCounter();
	const unsigned rowsPerJob = 64;
	DXRT_ParallelFor((height + rowsPerJob - 1) / rowsPerJob, [&](unsigned job) {
		const unsigned first = job * rowsPerJob;
		const unsigned end = (std::min)(first + rowsPerJob, height);
		memset(dest + first * rowPitch, 0, (end - first) * rowPitch);
		for (const auto& entry : megaEntries) {
			const unsigned top = (std::max)(first, static_cast<unsigned>(entry.y));
			const unsigned bottom = (std::min)(end, static_cast<unsigned>(entry.y + entry.height));
			for (unsigned row = top; row < bottom; ++row) {
				memcpy(dest + row * rowPitch + entry.x * 4,
					entry.data_copy + size_t(row - entry.y) * entry.width * 4,
					entry.width * 4);
			}
		}
	});
	for (auto& entry : megaEntries) {
		delete[] entry.data_copy;
		entry.data_copy = nullptr;
	}
	isRegistered = true;
	Com_Printf("DXRT: packed %d atlas tiles (%ux%u) in %.1f ms (CPU thread limit %u)\n",
		static_cast<int>(megaEntries.size()), static_cast<unsigned>(rowPitch / 4), height,
		1000.0 * (SDL_GetPerformanceCounter() - start) / SDL_GetPerformanceFrequency(),
		DXRT_JobThreads());
}

/*
=======================
iceMegaTexture::FindMegaTile
=======================
*/
void iceMegaTexture::FindMegaTile( const char* name, float& x, float& y, float& width, float& height )
{
	for( int i = 0; i < megaEntries.size(); i++ )
	{
		if( !strcmp( megaEntries[i].texturePath, name ) )
		{
			x	   = megaEntries[i].x;
			y	   = megaEntries[i].y;
			width  = megaEntries[i].width;
			height = megaEntries[i].height;
			return;
		}
	}

	for( int i = 0; i < megaEntries.size(); i++ )
	{
		if( strstr( megaEntries[i].texturePath, name ) )
		{
			x	   = megaEntries[i].x;
			y	   = megaEntries[i].y;
			width  = megaEntries[i].width;
			height = megaEntries[i].height;
			return;
		}
	}
	x	   = -1;
	y	   = -1;
	width  = -1;
	height = -1;
}
