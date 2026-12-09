// d3d12_composite.cpp
//

#include "d3d12_local.h"
#include "../dxrt_id4_proc.h"
#include "nv_helpers_dx12/BottomLevelASGenerator.h"
#include "nv_helpers_dx12/TopLevelASGenerator.h"
#include <vector>

tr_shader_program* g_compute_shader_hblur = nullptr;
tr_shader_program* g_compute_shader_vblur = nullptr;

extern bool g_clHwOnlyFrame;

// Both compute passes cover the whole frame.

tr_descriptor_set* g_compute_desc_set_hblur;
tr_descriptor_set* g_compute_desc_set_vblur;

tr_pipeline*	   g_compute_pipeline_hblur;
tr_pipeline*	   g_compute_pipeline_vblur;

struct CompositePostUniformBuffer_t
{
	
    int fxaa;
    int uiOnly;
    int ao, scaled;
    int upscaled, inputWidth, inputHeight, reserved;
    int viewX, viewY, viewWidth, viewHeight;
    float sceneExposure;
};

struct TemporalSettings {
    float jitterX, jitterY;
    int width, height;
    int x, y, viewWidth, viewHeight;
    int validHistory;
};

static tr_buffer* m_composite_uniform_buffer;
static tr_buffer* temporalUniformBuffer;
static tr_descriptor_set* temporalDescriptors;
static tr_shader_program* temporalProgram;
static tr_pipeline* temporalPipeline;
static tr_shader_program* scaledCompositeProgram;
static tr_pipeline* scaledCompositePipeline;

void GL_ShutdownTemporalPass()
{
    if (!temporalPipeline)
        return;
    tr_destroy_pipeline(renderer, temporalPipeline);
    tr_destroy_descriptor_set(renderer, temporalDescriptors);
    tr_destroy_shader_program(renderer, temporalProgram);
    tr_destroy_buffer(renderer, temporalUniformBuffer);
    temporalPipeline = nullptr;
    tr_destroy_pipeline(renderer, scaledCompositePipeline);
    tr_destroy_shader_program(renderer, scaledCompositeProgram);
}

void GL_InitCompositePass(tr_texture* albedoPass, tr_texture* lightPass, tr_texture* compositeStagingPass,
    tr_texture* compositePass, tr_texture* uiTexturePass, tr_texture* ambientOcclusion,
    tr_texture* reconstructed, tr_texture* depth, tr_texture* motion, tr_texture* history,
    tr_texture* hudless)
{
	Com_Printf( "Init Composite Pass...\n" );

	// Load the blur compute shader pass.
	{
		Com_Printf( "Loading Blur compute shader...\n" );

		// Open and read the file (with path fallbacks)
		auto dxrtReadFile = [](const char* name) -> std::string {
			std::vector<std::string> cands = { name };
			std::string n(name ? name : "");
			std::string stripped = n;
			bool hadPrefix = false;
			if (stripped.rfind("base/", 0) == 0) { stripped = stripped.substr(5); hadPrefix = true; }
			else if (stripped.rfind("baseq3/", 0) == 0) { stripped = stripped.substr(7); hadPrefix = true; }
			if (hadPrefix) cands.push_back(stripped);
			char exeBuf[MAX_PATH] = {};
			if (GetModuleFileNameA(NULL, exeBuf, MAX_PATH)) {
				std::string exe(exeBuf);
				auto pos = exe.find_last_of("\\/");
				std::string dir = (pos == std::string::npos) ? "." : exe.substr(0, pos);
				cands.push_back(dir + "\\" + n);
				if (hadPrefix) {
					cands.push_back(dir + "\\base\\" + stripped);
					cands.push_back(dir + "\\" + stripped);
					cands.push_back(dir + "\\..\\src\\renderer_dx12_rtx\\" + stripped);
				}
			}
			for (auto& c : cands) { std::ifstream f(c); if (f.good()) { std::stringstream ss; ss << f.rdbuf(); return ss.str(); } }
			throw std::logic_error(std::string("Cannot find shader file: ") + n);
		};
		std::string sShader = dxrtReadFile("base/shaders/compute/blur.hlsl");

		tr_create_shader_program_compute( renderer, ( uint32_t )sShader.size(), ( LPBYTE )sShader.c_str(), "hblur_main", &g_compute_shader_hblur );
		tr_create_shader_program_compute( renderer, ( uint32_t )sShader.size(), ( LPBYTE )sShader.c_str(), "vblur_main", &g_compute_shader_vblur );

		
		{
			std::vector<tr_descriptor> descriptors( 8 );
			descriptors[0].type			 = tr_descriptor_type_texture_srv;
			descriptors[0].count		 = 1;
			descriptors[0].binding		 = 0;
			descriptors[0].shader_stages = tr_shader_stage_comp;

			descriptors[1].type			 = tr_descriptor_type_texture_srv;
			descriptors[1].count		 = 1;
			descriptors[1].binding		 = 1;
			descriptors[1].shader_stages = tr_shader_stage_comp;

			descriptors[2].type			 = tr_descriptor_type_texture_uav;
			descriptors[2].count		 = 1;
			descriptors[2].binding		 = 2;
			descriptors[2].shader_stages = tr_shader_stage_comp;

			descriptors[3].type			 = tr_descriptor_type_uniform_buffer_cbv;
			descriptors[3].count		 = 1;
			descriptors[3].binding		 = 3;
			descriptors[3].shader_stages = tr_shader_stage_comp;

			descriptors[4].type			 = tr_descriptor_type_texture_srv;
			descriptors[4].count		 = 1;
			descriptors[4].binding		 = 4;
			descriptors[4].shader_stages = tr_shader_stage_comp;

            for (int slot = 5; slot <= 6; ++slot) {
                descriptors[slot] = descriptors[4];
                descriptors[slot].binding = slot;
            }
            descriptors[7] = descriptors[2];
            descriptors[7].binding = 10;
            tr_create_descriptor_set(renderer, (uint32_t)descriptors.size(), descriptors.data(), &g_compute_desc_set_hblur);
			tr_create_descriptor_set( renderer, ( uint32_t )descriptors.size(), descriptors.data(), &g_compute_desc_set_vblur );

			tr_pipeline_settings pipeline_settings = {};
			tr_create_compute_pipeline( renderer, g_compute_shader_hblur, g_compute_desc_set_hblur, &pipeline_settings, &g_compute_pipeline_hblur );
			tr_create_compute_pipeline( renderer, g_compute_shader_vblur, g_compute_desc_set_vblur, &pipeline_settings, &g_compute_pipeline_vblur );

			tr_create_uniform_buffer( renderer, sizeof( CompositePostUniformBuffer_t ), true, &m_composite_uniform_buffer );

			// Update descriptor sets
			{
				// hblur
				g_compute_desc_set_hblur->descriptors[0].textures[0]		   = lightPass;
				g_compute_desc_set_hblur->descriptors[1].textures[0]		   = albedoPass;
				g_compute_desc_set_hblur->descriptors[2].textures[0]		   = compositeStagingPass;
				g_compute_desc_set_hblur->descriptors[3].uniform_buffers[0] = m_composite_uniform_buffer;
				g_compute_desc_set_hblur->descriptors[4].textures[0]		   = uiTexturePass;
				g_compute_desc_set_hblur->descriptors[5].textures[0] = ambientOcclusion;
                g_compute_desc_set_hblur->descriptors[6].textures[0] = reconstructed;
                g_compute_desc_set_hblur->descriptors[7].textures[0] = hudless;
                tr_update_descriptor_set(renderer, g_compute_desc_set_hblur);
				// vblur
				g_compute_desc_set_vblur->descriptors[0].textures[0]		   = compositeStagingPass;
				g_compute_desc_set_vblur->descriptors[1].textures[0]		   = albedoPass;
				g_compute_desc_set_vblur->descriptors[2].textures[0]		   = compositePass;
				g_compute_desc_set_vblur->descriptors[3].uniform_buffers[0] = m_composite_uniform_buffer;
				g_compute_desc_set_vblur->descriptors[4].textures[0]		   = uiTexturePass;
				g_compute_desc_set_vblur->descriptors[5].textures[0] = ambientOcclusion;
                g_compute_desc_set_vblur->descriptors[6].textures[0] = reconstructed;
                g_compute_desc_set_vblur->descriptors[7].textures[0] = hudless;
                tr_update_descriptor_set(renderer, g_compute_desc_set_vblur);
			}
		}
        if (!temporalPipeline) {
            tr_create_shader_program_compute(renderer, (uint32_t)sShader.size(),
                (LPBYTE)sShader.c_str(), "scaled_composite_main", &scaledCompositeProgram);
            tr_pipeline_settings scaledSettings = {};
            tr_create_compute_pipeline(renderer, scaledCompositeProgram, g_compute_desc_set_vblur,
                &scaledSettings, &scaledCompositePipeline);
            tr_create_shader_program_compute(renderer, (uint32_t)sShader.size(),
                (LPBYTE)sShader.c_str(), "temporal_main", &temporalProgram);
            tr_descriptor descriptors[6] = {};
            tr_texture* inputs[] = { albedoPass, reconstructed, nullptr, depth, motion, history };
            const uint32_t bindings[] = { 1, 2, 11, 7, 8, 9 };
            for (int i = 0; i < 6; ++i) {
                descriptors[i].type = tr_descriptor_type_texture_srv;
                descriptors[i].count = 1;
                descriptors[i].binding = bindings[i];
                descriptors[i].shader_stages = tr_shader_stage_comp;
            }
            descriptors[1].type = tr_descriptor_type_texture_uav;
            descriptors[2].type = tr_descriptor_type_uniform_buffer_cbv;
            tr_create_descriptor_set(renderer, 6, descriptors, &temporalDescriptors);
            tr_create_uniform_buffer(renderer, sizeof(TemporalSettings), true, &temporalUniformBuffer);
            for (int i = 0; i < 6; ++i) {
                if (i == 2)
                    temporalDescriptors->descriptors[i].uniform_buffers[0] = temporalUniformBuffer;
                else
                    temporalDescriptors->descriptors[i].textures[0] = inputs[i];
            }
            tr_update_descriptor_set(renderer, temporalDescriptors);
            tr_pipeline_settings pipelineSettings = {};
            tr_create_compute_pipeline(renderer, temporalProgram, temporalDescriptors, &pipelineSettings, &temporalPipeline);
        }
	}
}

void GL_TemporalPass(ID3D12GraphicsCommandList4* list, ID3D12CommandAllocator* allocator,
    tr_texture* output, tr_texture* history, bool validHistory, float jitterX, float jitterY,
    int width, int height, int x, int y, int viewWidth, int viewHeight)
{
    const TemporalSettings settings = { jitterX, jitterY, width, height, x, y, viewWidth, viewHeight, validHistory };
    memcpy(temporalUniformBuffer->cpu_mapped_address, &settings, sizeof(settings));
    tr_cmd_pool pool = {};
    pool.dx_cmd_alloc = allocator;
    pool.renderer = renderer;
    tr_cmd cmd = {};
    cmd.cmd_pool = &pool;
    cmd.dx_cmd_list = list;
    tr_cmd_image_transition(&cmd, output, tr_texture_usage_sampled_image, tr_texture_usage_storage_image);
    tr_cmd_bind_pipeline(&cmd, temporalPipeline);
    tr_cmd_bind_descriptor_sets(&cmd, temporalPipeline, temporalDescriptors);
    tr_cmd_dispatch(&cmd, (output->width + 7) / 8, (output->height + 7) / 8, 1);
    const auto read = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    const D3D12_RESOURCE_BARRIER copyBarriers[] = {
        CD3DX12_RESOURCE_BARRIER::Transition(output->dx_resource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE),
        CD3DX12_RESOURCE_BARRIER::Transition(history->dx_resource, read, D3D12_RESOURCE_STATE_COPY_DEST)
    };
    list->ResourceBarrier(2, copyBarriers);
    list->CopyResource(history->dx_resource, output->dx_resource);
    const D3D12_RESOURCE_BARRIER readBarriers[] = {
        CD3DX12_RESOURCE_BARRIER::Transition(output->dx_resource, D3D12_RESOURCE_STATE_COPY_SOURCE, read),
        CD3DX12_RESOURCE_BARRIER::Transition(history->dx_resource, D3D12_RESOURCE_STATE_COPY_DEST, read)
    };
    list->ResourceBarrier(2, readBarriers);
}

void GL_CompositePass(
	tr_texture* albedoPass, tr_texture* lightPass, tr_texture* compositeStagingPass, tr_texture* compositePas,
    ID3D12GraphicsCommandList4* cmdList, ID3D12CommandAllocator* commandAllocator,
    bool ao, bool scaled, bool upscaled, int inputWidth, int inputHeight,
    int viewX, int viewY, int viewWidth, int viewHeight, tr_texture* hudless, bool frameGeneration)
{
	tr_cmd		cmd	 = {};
	tr_cmd_pool pool = {};

	pool.dx_cmd_alloc = commandAllocator;
	pool.renderer	  = renderer;
	cmd.cmd_pool	  = &pool;
	cmd.dx_cmd_list	  = cmdList;

    // The DS ray shader already outputs tone-mapped color. The legacy gain
    // clips the torch-lit world again during both native and scaled composition.
    const bool dsLighting = DXRT_IdTech4LightingActive() &&
        (tr.dxr_refdef.rdflags & RDF_OEDS_RTX_LIGHTS);
    const CompositePostUniformBuffer_t settings = {
        ri.Cvar_Get("r_useFXAA", "0", CVAR_ARCHIVE)->integer,
        g_clHwOnlyFrame, ao, scaled, upscaled, inputWidth, inputHeight, frameGeneration,
        viewX, viewY, viewWidth, viewHeight, dsLighting ? 1.0f : 3.5f
    };
    memcpy(m_composite_uniform_buffer->cpu_mapped_address, &settings, sizeof(settings));
    const int width = compositePas->width;
    const int height = compositePas->height;
    constexpr int tileSize = 1024;

    if (!settings.uiOnly && !settings.scaled) {
        tr_cmd_image_transition(&cmd, compositeStagingPass, tr_texture_usage_sampled_image, tr_texture_usage_storage_image);
        tr_cmd_bind_pipeline(&cmd, g_compute_pipeline_hblur);
        tr_cmd_bind_descriptor_sets(&cmd, g_compute_pipeline_hblur, g_compute_desc_set_hblur);
        tr_cmd_dispatch(&cmd, (width + tileSize - 1) / tileSize, height, 1);
        tr_cmd_image_transition(&cmd, compositeStagingPass, tr_texture_usage_storage_image, tr_texture_usage_sampled_image);
    }

    tr_cmd_image_transition(&cmd, compositePas, tr_texture_usage_sampled_image, tr_texture_usage_storage_image);
    if (frameGeneration)
        tr_cmd_image_transition(&cmd, hudless, tr_texture_usage_sampled_image, tr_texture_usage_storage_image);
    tr_cmd_bind_pipeline(&cmd, scaled ? scaledCompositePipeline : g_compute_pipeline_vblur);
    tr_cmd_bind_descriptor_sets(&cmd, g_compute_pipeline_vblur, g_compute_desc_set_vblur);
    if (scaled)
        tr_cmd_dispatch(&cmd, (width + 7) / 8, (height + 7) / 8, 1);
    else
        tr_cmd_dispatch(&cmd, width, (height + tileSize - 1) / tileSize, 1);
    if (frameGeneration)
        tr_cmd_image_transition(&cmd, hudless, tr_texture_usage_storage_image, tr_texture_usage_sampled_image);
    tr_cmd_image_transition(&cmd, compositePas, tr_texture_usage_storage_image, tr_texture_usage_sampled_image);
}
