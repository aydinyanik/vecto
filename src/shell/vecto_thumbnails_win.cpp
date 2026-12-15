// VectoThumbnails.dll: Windows Explorer thumbnails for .vecto files. Shows the
// Thumbnail.png that Vecto stores in a project when it saves; nothing is rendered
// here. Explorer runs the handler in an isolated process and passes the file as a
// stream (IInitializeWithStream). Registered by Settings > Interface (zip copies,
// per user) or by the Store package manifest. Standard library, Win32 and WIC only.
#include "../document/project_thumbnail.hpp"

#include <windows.h>
#include <shlwapi.h>
#include <thumbcache.h>
#include <wincodec.h>

#include <atomic>
#include <istream>
#include <new>
#include <streambuf>

namespace {

// {BD6C0A91-56AA-4DA1-82AC-E42231B8048A}; the same id is written by Vecto's file type
// registration (file_type_registration_win.cpp) and the Store manifest.
constexpr CLSID kThumbnailProvider = {0xbd6c0a91, 0x56aa, 0x4da1, {0x82, 0xac, 0xe4, 0x22, 0x31, 0xb8, 0x04, 0x8a}};

std::atomic<long> live_objects{0};

// Read-only, seekable std::streambuf over the IStream Explorer provides.
class StreamBuffer final : public std::streambuf {
 public:
  explicit StreamBuffer(IStream& stream) : stream_(stream) {}

 protected:
  int_type underflow() override {
    ULONG read{};
    const HRESULT result = stream_.Read(buffer_, sizeof(buffer_), &read);
    if (FAILED(result) || read == 0) return traits_type::eof();
    setg(buffer_, buffer_, buffer_ + read);
    return traits_type::to_int_type(*gptr());
  }

  pos_type seekoff(off_type offset, std::ios_base::seekdir direction, std::ios_base::openmode) override {
    LARGE_INTEGER move{};
    DWORD origin = STREAM_SEEK_SET;
    if (direction == std::ios_base::cur) {
      // The stream is ahead of the reader by the bytes still buffered.
      move.QuadPart = offset - static_cast<off_type>(egptr() - gptr());
      origin = STREAM_SEEK_CUR;
    } else {
      move.QuadPart = offset;
      origin = direction == std::ios_base::end ? STREAM_SEEK_END : STREAM_SEEK_SET;
    }
    ULARGE_INTEGER position{};
    if (FAILED(stream_.Seek(move, origin, &position))) return pos_type(off_type(-1));
    setg(buffer_, buffer_, buffer_);
    return pos_type(static_cast<off_type>(position.QuadPart));
  }

  pos_type seekpos(pos_type position, std::ios_base::openmode mode) override {
    return seekoff(off_type(position), std::ios_base::beg, mode);
  }

 private:
  IStream& stream_;
  char buffer_[64 * 1024];
};

template <class T>
void release(T*& object) {
  if (object) object->Release();
  object = nullptr;
}

// Decodes `png`, fits it inside `side` pixels and returns a top-down 32-bit BGRA DIB.
HRESULT png_bitmap(const std::string& png, UINT side, HBITMAP& bitmap) {
  IWICImagingFactory* factory{};
  IStream* memory{};
  IWICBitmapDecoder* decoder{};
  IWICBitmapFrameDecode* frame{};
  IWICBitmapScaler* scaler{};
  IWICFormatConverter* converter{};
  HRESULT result = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&factory));
  if (SUCCEEDED(result)) {
    memory = SHCreateMemStream(reinterpret_cast<const BYTE*>(png.data()), static_cast<UINT>(png.size()));
    if (!memory) result = E_OUTOFMEMORY;
  }
  if (SUCCEEDED(result))
    result = factory->CreateDecoderFromStream(memory, nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
  if (SUCCEEDED(result)) result = decoder->GetFrame(0, &frame);
  UINT width{}, height{};
  if (SUCCEEDED(result)) result = frame->GetSize(&width, &height);
  if (SUCCEEDED(result) && (width == 0 || height == 0)) result = E_FAIL;
  IWICBitmapSource* source = frame;
  if (SUCCEEDED(result) && side > 0 && (width > side || height > side)) {
    const double fit = static_cast<double>(side) / static_cast<double>(width > height ? width : height);
    const UINT fitted_width = width * fit < 1.0 ? 1U : static_cast<UINT>(width * fit);
    const UINT fitted_height = height * fit < 1.0 ? 1U : static_cast<UINT>(height * fit);
    result = factory->CreateBitmapScaler(&scaler);
    if (SUCCEEDED(result))
      result = scaler->Initialize(frame, fitted_width, fitted_height, WICBitmapInterpolationModeFant);
    if (SUCCEEDED(result)) {
      source = scaler;
      width = fitted_width;
      height = fitted_height;
    }
  }
  if (SUCCEEDED(result)) result = factory->CreateFormatConverter(&converter);
  if (SUCCEEDED(result))
    result = converter->Initialize(source, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                   WICBitmapPaletteTypeCustom);
  if (SUCCEEDED(result)) {
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = static_cast<LONG>(width);
    info.bmiHeader.biHeight = -static_cast<LONG>(height);  // Top-down rows.
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels{};
    HBITMAP created = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!created) {
      result = E_OUTOFMEMORY;
    } else {
      const UINT stride = width * 4;
      result = converter->CopyPixels(nullptr, stride, stride * height, static_cast<BYTE*>(pixels));
      if (SUCCEEDED(result)) bitmap = created;
      else DeleteObject(created);
    }
  }
  release(converter);
  release(scaler);
  release(frame);
  release(decoder);
  release(memory);
  release(factory);
  return result;
}

class ThumbnailProvider final : public IInitializeWithStream, public IThumbnailProvider {
 public:
  ThumbnailProvider() { ++live_objects; }

  IFACEMETHODIMP QueryInterface(REFIID id, void** object) override {
    static const QITAB interfaces[] = {
        QITABENT(ThumbnailProvider, IInitializeWithStream),
        QITABENT(ThumbnailProvider, IThumbnailProvider),
        {nullptr, 0},
    };
    return QISearch(this, interfaces, id, object);
  }

  IFACEMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(++references_); }

  IFACEMETHODIMP_(ULONG) Release() override {
    const long remaining = --references_;
    if (remaining == 0) delete this;
    return static_cast<ULONG>(remaining);
  }

  IFACEMETHODIMP Initialize(IStream* stream, DWORD) override {
    if (!stream) return E_INVALIDARG;
    if (stream_) return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);
    stream_ = stream;
    stream_->AddRef();
    return S_OK;
  }

  IFACEMETHODIMP GetThumbnail(UINT side, HBITMAP* bitmap, WTS_ALPHATYPE* alpha) override {
    if (!bitmap || !alpha) return E_POINTER;
    *bitmap = nullptr;
    *alpha = WTSAT_ARGB;
    if (!stream_) return E_UNEXPECTED;
    try {
      StreamBuffer buffer(*stream_);
      std::istream archive(&buffer);
      const auto png = vecto::core::project_storage::read_archive_thumbnail(archive);
      // No thumbnail (saved before thumbnails or by a failed render): Explorer keeps the icon.
      if (!png) return E_FAIL;
      return png_bitmap(*png, side, *bitmap);
    } catch (...) {
      return E_FAIL;
    }
  }

 private:
  ~ThumbnailProvider() {
    release(stream_);
    --live_objects;
  }

  std::atomic<long> references_{1};
  IStream* stream_{};
};

class Factory final : public IClassFactory {
 public:
  IFACEMETHODIMP QueryInterface(REFIID id, void** object) override {
    static const QITAB interfaces[] = {
        QITABENT(Factory, IClassFactory),
        {nullptr, 0},
    };
    return QISearch(this, interfaces, id, object);
  }

  // The factory is static; its lifetime is the module's.
  IFACEMETHODIMP_(ULONG) AddRef() override { return 2; }
  IFACEMETHODIMP_(ULONG) Release() override { return 1; }

  IFACEMETHODIMP CreateInstance(IUnknown* outer, REFIID id, void** object) override {
    if (!object) return E_POINTER;
    *object = nullptr;
    if (outer) return CLASS_E_NOAGGREGATION;
    auto* provider = new (std::nothrow) ThumbnailProvider();
    if (!provider) return E_OUTOFMEMORY;
    const HRESULT result = provider->QueryInterface(id, object);
    provider->Release();
    return result;
  }

  IFACEMETHODIMP LockServer(BOOL lock) override {
    if (lock) ++live_objects;
    else --live_objects;
    return S_OK;
  }
};

Factory class_factory;

}  // namespace

STDAPI DllGetClassObject(REFCLSID clsid, REFIID id, void** object) {
  if (!object) return E_POINTER;
  *object = nullptr;
  if (!IsEqualCLSID(clsid, kThumbnailProvider)) return CLASS_E_CLASSNOTAVAILABLE;
  return class_factory.QueryInterface(id, object);
}

STDAPI DllCanUnloadNow() {
  return live_objects == 0 ? S_OK : S_FALSE;
}
