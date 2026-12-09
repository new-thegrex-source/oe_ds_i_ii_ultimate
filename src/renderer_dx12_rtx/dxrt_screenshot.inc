namespace {

struct ScreenshotRequest {
	std::string path;
	bool jpeg = false;
	bool silent = false;
};

ScreenshotRequest dxrtScreenshot;
ComPtr<ID3D12Resource> dxrtReadback;
D3D12_PLACED_SUBRESOURCE_FOOTPRINT dxrtScreenshotLayout;

void DXRT_RequestScreenshot(bool jpeg)
{
	if (!dxrtScreenshot.path.empty()) {
		ri.Printf(PRINT_ALL, "DXRT: a screenshot is already queued\n");
		return;
	}
	ScreenshotRequest shot;
	shot.jpeg = jpeg;
	const char* extension = jpeg ? "jpg" : "tga";
	const char* name = ri.Cmd_Argv(1);
	shot.silent = name && !Q_stricmp(name, "silent");
	if (name && *name && !shot.silent) {
		if (strpbrk(name, "/\\:") || strstr(name, "..") || strlen(name) >= MAX_QPATH - 18) {
			ri.Printf(PRINT_ALL, "Usage: %s [filename | silent]\n",
				jpeg ? "screenshotJPEG" : "screenshot");
			return;
		}
		shot.path = std::string("screenshots/") + name + "." + extension;
	} else {
		for (int number = 0; number < 10000; ++number) {
			char path[MAX_QPATH];
			snprintf(path, sizeof(path), "screenshots/shot%04d.%s", number, extension);
			if (!ri.FS_FileExists(path)) {
				shot.path = path;
				break;
			}
		}
	}
	if (shot.path.empty()) {
		ri.Printf(PRINT_ALL, "DXRT: no free screenshot filename\n");
		return;
	}
	dxrtScreenshot = std::move(shot);
}

void DXRT_Screenshot_f() { DXRT_RequestScreenshot(false); }
void DXRT_ScreenshotJPEG_f() { DXRT_RequestScreenshot(true); }

void DXRT_RecordScreenshot(ID3D12Resource* target, D3D12_RESOURCE_STATES state)
{
	if (dxrtScreenshot.path.empty()) return;
	const auto desc = target->GetDesc();
	UINT64 size = 0;
	m_device->GetCopyableFootprints(&desc, 0, 1, 0, &dxrtScreenshotLayout, nullptr, nullptr, &size);
	const auto result = m_device->CreateCommittedResource(
		&CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_READBACK), D3D12_HEAP_FLAG_NONE,
		&CD3DX12_RESOURCE_DESC::Buffer(size), D3D12_RESOURCE_STATE_COPY_DEST,
		nullptr, IID_PPV_ARGS(dxrtReadback.ReleaseAndGetAddressOf()));
	if (FAILED(result)) {
		ri.Printf(PRINT_WARNING, "DXRT: could not allocate screenshot readback\n");
		dxrtScreenshot = {};
		return;
	}
	const CD3DX12_TEXTURE_COPY_LOCATION source(target, 0u);
	const CD3DX12_TEXTURE_COPY_LOCATION destination(dxrtReadback.Get(), dxrtScreenshotLayout);
	m_commandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(
		target, state, D3D12_RESOURCE_STATE_COPY_SOURCE));
	m_commandList->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
	m_commandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(
		target, D3D12_RESOURCE_STATE_COPY_SOURCE, state));
}

bool DXRT_SaveJpeg(const char* path, UINT width, UINT height, std::vector<byte>& pixels)
{
	const struct Apartment {
		HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		~Apartment() { if (SUCCEEDED(hr)) CoUninitialize(); }
	} apartment;
	if (FAILED(apartment.hr) && apartment.hr != RPC_E_CHANGED_MODE) return false;

	ComPtr<IWICImagingFactory> factory;
	ComPtr<IStream> stream;
	ComPtr<IWICBitmapEncoder> encoder;
	ComPtr<IWICBitmapFrameEncode> frame;
	ComPtr<IPropertyBag2> options;
	if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
	    FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) ||
	    FAILED(factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &encoder)) ||
	    FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
	    FAILED(encoder->CreateNewFrame(&frame, &options))) return false;
	if (options) {
		PROPBAG2 option = {};
		wchar_t qualityName[] = L"ImageQuality";
		option.pstrName = qualityName;
		VARIANT quality = {};
		quality.vt = VT_R4;
		quality.fltVal = 0.90f;
		options->Write(1, &option, &quality);
	}
	WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
	if (FAILED(frame->Initialize(options.Get())) ||
	    FAILED(frame->SetSize(width, height)) ||
	    FAILED(frame->SetPixelFormat(&format)) || format != GUID_WICPixelFormat24bppBGR ||
	    FAILED(frame->WritePixels(height, width * 3, static_cast<UINT>(pixels.size()), pixels.data())) ||
	    FAILED(frame->Commit()) || FAILED(encoder->Commit())) return false;
	STATSTG stat = {};
	HGLOBAL memory = nullptr;
	if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.HighPart ||
	    stat.cbSize.LowPart > INT_MAX || FAILED(GetHGlobalFromStream(stream.Get(), &memory))) return false;
	const void* data = GlobalLock(memory);
	if (!data) return false;
	ri.FS_WriteFile(path, data, static_cast<int>(stat.cbSize.LowPart));
	GlobalUnlock(memory);
	return true;
}

void DXRT_CompleteScreenshot()
{
	if (!dxrtReadback) return;
	GL_WaitForPreviousFrame();
	const auto& image = dxrtScreenshotLayout.Footprint;
	void* mapped = nullptr;
	const D3D12_RANGE read = {0, static_cast<SIZE_T>(dxrtScreenshotLayout.Offset) + size_t(image.RowPitch) * image.Height};
	bool saved = false;
	if (SUCCEEDED(dxrtReadback->Map(0, &read, &mapped))) {
		const size_t header = dxrtScreenshot.jpeg ? 0 : 18;
		std::vector<byte> pixels(header + size_t(image.Width) * image.Height * 3);
		const auto* start = static_cast<const byte*>(mapped) + dxrtScreenshotLayout.Offset;
		for (UINT y = 0; y < image.Height; ++y) {
			const byte* source = start + size_t(y) * image.RowPitch;
			byte* dest = pixels.data() + header + size_t(y) * image.Width * 3;
			for (UINT x = 0; x < image.Width; ++x, source += 4, dest += 3) {
				dest[0] = source[2];
				dest[1] = source[1];
				dest[2] = source[0];
			}
		}
		const D3D12_RANGE noWrite = {0, 0};
		dxrtReadback->Unmap(0, &noWrite);
		if (dxrtScreenshot.jpeg) {
			saved = DXRT_SaveJpeg(dxrtScreenshot.path.c_str(), image.Width, image.Height, pixels);
		} else {
			pixels[2] = 2;
			pixels[12] = byte(image.Width);
			pixels[13] = byte(image.Width >> 8);
			pixels[14] = byte(image.Height);
			pixels[15] = byte(image.Height >> 8);
			pixels[16] = 24;
			pixels[17] = 0x20;
			ri.FS_WriteFile(dxrtScreenshot.path.c_str(), pixels.data(), static_cast<int>(pixels.size()));
			saved = true;
		}
	}
	if (!saved) ri.Printf(PRINT_WARNING, "DXRT: could not write %s\n", dxrtScreenshot.path.c_str());
	else if (!dxrtScreenshot.silent) ri.Printf(PRINT_ALL, "Wrote %s\n", dxrtScreenshot.path.c_str());
	dxrtReadback.Reset();
	dxrtScreenshot = {};
}

} // namespace
