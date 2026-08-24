// COM entry points and class factory.
//
// LogonUI finds this DLL through the registry (see scripts/install.ps1), loads it, and
// calls DllGetClassObject to obtain a factory for CLSID_QrCredentialProvider.

#include <windows.h>
#include <new>

#include "Guid.h"
#include "Log.h"
#include "QrProvider.h"

namespace {

// Outstanding COM objects and server locks. DllCanUnloadNow reports whether the DLL can
// be safely unloaded; getting this wrong means either a leak inside LogonUI or an
// unload while a live pointer is still in use.
LONG g_objectCount = 0;
HINSTANCE g_instance = nullptr;

void ObjectAddRef() { InterlockedIncrement(&g_objectCount); }
void ObjectRelease() { InterlockedDecrement(&g_objectCount); }

class ClassFactory : public IClassFactory {
public:
    ClassFactory() : _refs(1) { ObjectAddRef(); }

    IFACEMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&_refs); }

    IFACEMETHODIMP_(ULONG) Release() {
        const LONG remaining = InterlockedDecrement(&_refs);
        if (remaining == 0) delete this;
        return remaining;
    }

    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) {
        if (!ppv) return E_POINTER;

        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }

        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    IFACEMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;

        // Aggregation is not supported and LogonUI never asks for it.
        if (outer) return CLASS_E_NOAGGREGATION;

        QrProvider* provider = new (std::nothrow) QrProvider();
        if (!provider) return E_OUTOFMEMORY;

        const HRESULT hr = provider->QueryInterface(riid, ppv);
        provider->Release();
        return hr;
    }

    IFACEMETHODIMP LockServer(BOOL lock) {
        if (lock) ObjectAddRef();
        else ObjectRelease();
        return S_OK;
    }

private:
    ~ClassFactory() { ObjectRelease(); }

    LONG _refs;
};

}  // namespace

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_instance = instance;

        LogBootMarker(L"DLL_PROCESS_ATTACH");
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;

    if (rclsid != CLSID_QrCredentialProvider) return CLASS_E_CLASSNOTAVAILABLE;

    LogInit();
    LogWrite(L"DllGetClassObject");

    ClassFactory* factory = new (std::nothrow) ClassFactory();
    if (!factory) return E_OUTOFMEMORY;

    const HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

STDAPI DllCanUnloadNow() {
    return (g_objectCount == 0) ? S_OK : S_FALSE;
}
