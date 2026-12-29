// The two desktop children share a device, but each HWND owns its
// own visual. No DComp target or drawing operation ever targets Explorer.
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dcomp.h>

bool displayError(const char *stage,DWORD code){
#ifdef PROBE
    printf("display failure: %s 0x%08lx\n",stage,code);
#else
    (void)stage;(void)code;
#endif
    return false;
}
// Only read the integrity RID, never change permissions or request elevation.
DWORD integrityOf(HANDLE process){
    HANDLE token=nullptr;
    if(!process||!OpenProcessToken(process,TOKEN_QUERY,&token))return MAXDWORD;
    alignas(TOKEN_MANDATORY_LABEL) BYTE label[256]={};DWORD bytes=0,level=MAXDWORD;
    if(GetTokenInformation(token,TokenIntegrityLevel,label,sizeof(label),&bytes)){
        PSID sid=((TOKEN_MANDATORY_LABEL*)label)->Label.Sid;
        if(IsValidSid(sid)&&*GetSidSubAuthorityCount(sid))level=*GetSidSubAuthority(sid,*GetSidSubAuthorityCount(sid)-1);
    }
    CloseHandle(token);return level;
}
template<class T> struct ComRef {
    T *p=nullptr;
    ComRef()=default;
    ComRef(const ComRef&)=delete;
    ComRef& operator=(const ComRef&)=delete;
    T *operator->()const{return p;}
    void reset(){if(p){p->Release();p=nullptr;}}
    ~ComRef(){reset();}
};
#define CHECK_FRAME(call) do { HRESULT hr=(call); if(FAILED(hr))return displayError(#call,(DWORD)hr); } while(0)
struct Graphics {
    ComRef<ID3D11Device> device;
    ComRef<ID3D11DeviceContext> context;
    ComRef<IDXGIFactory2> factory;
    ComRef<IDCompositionDevice> compositor;
    bool start(){
        if(compositor.p)return true;
        CHECK_FRAME(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            nullptr,0,D3D11_SDK_VERSION,&device.p,nullptr,&context.p));
        ComRef<IDXGIDevice> dx;ComRef<IDXGIAdapter> adapter;
        CHECK_FRAME(device->QueryInterface(IID_PPV_ARGS(&dx.p)));
        CHECK_FRAME(dx->GetAdapter(&adapter.p));
        CHECK_FRAME(adapter->GetParent(IID_PPV_ARGS(&factory.p)));
        CHECK_FRAME(DCompositionCreateDevice(dx.p,IID_PPV_ARGS(&compositor.p)));
        return true;
    }
    void stop(){compositor.reset();factory.reset();context.reset();device.reset();}
} gpu;

#ifdef PROBE
// Probe-only readback from our private back buffer BEFORE Present, never from the screen.
bool (*inspectTexture)(ID3D11Texture2D*,const DWORD*,UINT,UINT)=nullptr;
#endif
struct PaneFrame {
    ComRef<IDCompositionTarget> target;
    ComRef<IDCompositionVisual> visual;
    ComRef<IDXGISwapChain1> chain;
    ComRef<ID3D11Texture2D> upload;
    UINT width=0,height=0,frames=0;
    void clear(){upload.reset();target.reset();visual.reset();chain.reset();width=height=frames=0;}
    bool setup(HWND wnd,UINT w,UINT h){
        DXGI_SWAP_CHAIN_DESC1 desc={};
        desc.Width=w;desc.Height=h;desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.SampleDesc.Count=1;
        desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;desc.BufferCount=2;
        desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;desc.AlphaMode=DXGI_ALPHA_MODE_PREMULTIPLIED;
        CHECK_FRAME(gpu.factory->CreateSwapChainForComposition(gpu.device.p,&desc,nullptr,&chain.p));
        // TRUE only orders the visual above our native EDIT (whose text is mirrored
        // into the same bitmap). It has no effect on desktop/application z-order.
        CHECK_FRAME(gpu.compositor->CreateTargetForHwnd(wnd,TRUE,&target.p));
        CHECK_FRAME(gpu.compositor->CreateVisual(&visual.p));
        CHECK_FRAME(visual->SetContent(chain.p));
        CHECK_FRAME(target->SetRoot(visual.p));
        CHECK_FRAME(gpu.compositor->Commit());
        width=w;height=h;return true;
    }
    // Bound the upload queue to one reusable surface per pane. RowPitch may
    // include padding, especially after a resize or on a fractional DPI scale.
    bool copyPixels(ID3D11Texture2D *dest,const DWORD *bits){
        if(!upload.p){
            D3D11_TEXTURE2D_DESC d={};dest->GetDesc(&d);
            d.Usage=D3D11_USAGE_STAGING;d.BindFlags=d.MiscFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
            if(FAILED(gpu.device->CreateTexture2D(&d,nullptr,&upload.p)))return false;
        }
        D3D11_MAPPED_SUBRESOURCE map={};
        if(FAILED(gpu.context->Map(upload.p,0,D3D11_MAP_WRITE,0,&map)))return false;
        for(UINT y=0;y<height;y++)memcpy((BYTE*)map.pData+size_t(y)*map.RowPitch,bits+size_t(y)*width,width*4);
        gpu.context->Unmap(upload.p,0);
        gpu.context->CopyResource(dest,upload.p);
        return true;
    }
    bool submit(HWND wnd,const DWORD *bits,UINT w,UINT h){
        if(!chain.p){
            if(!setup(wnd,w,h)){clear();return false;}
        }else if(w!=width||h!=height){
            upload.reset();
            CHECK_FRAME(chain->ResizeBuffers(0,w,h,DXGI_FORMAT_UNKNOWN,0));
            width=w;height=h;
        }
        ComRef<ID3D11Texture2D> buffer;
        CHECK_FRAME(chain->GetBuffer(0,IID_PPV_ARGS(&buffer.p)));
        // Retain the original path on drivers that cannot map a staging texture.
        if(!copyPixels(buffer.p,bits))gpu.context->UpdateSubresource(buffer.p,0,nullptr,bits,w*4,0);
#ifdef PROBE
        if(inspectTexture&&!inspectTexture(buffer.p,bits,w,h))return false;
#endif
        // Only submit in response to content/size changes. No animation loop.
        HRESULT status=chain->Present(0,0);
        if(status!=S_OK)return displayError("Present",status);
#ifdef PROBE
        ++frames;
#endif
        return true;
    }
} boardFrame,editFrame;
#undef CHECK_FRAME
