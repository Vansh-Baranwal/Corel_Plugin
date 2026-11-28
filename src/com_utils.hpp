#pragma once

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <oleauto.h>
#include <oaidl.h>

#include <atomic>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace corel_outline {

/** Lightweight intrusive COM smart pointer with zero ATL dependency. */
template <typename T>
class ComPtr {
public:
    ComPtr() noexcept : ptr_(nullptr) {}
    ComPtr(std::nullptr_t) noexcept : ptr_(nullptr) {}

    explicit ComPtr(T* p, bool add_ref = true) noexcept : ptr_(p) {
        if (ptr_ && add_ref) {
            ptr_->AddRef();
        }
    }

    ComPtr(const ComPtr& other) noexcept : ptr_(other.ptr_) {
        if (ptr_) {
            ptr_->AddRef();
        }
    }

    ComPtr(ComPtr&& other) noexcept : ptr_(other.ptr_) {
        other.ptr_ = nullptr;
    }

    ~ComPtr() { Reset(); }

    ComPtr& operator=(const ComPtr& other) noexcept {
        if (this != &other) {
            ComPtr(other).Swap(*this);
        }
        return *this;
    }

    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != &other) {
            Reset();
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }

    ComPtr& operator=(std::nullptr_t) noexcept {
        Reset();
        return *this;
    }

    void Reset(T* p = nullptr, bool add_ref = false) noexcept {
        T* old = ptr_;
        ptr_ = p;
        if (ptr_ && add_ref) {
            ptr_->AddRef();
        }
        if (old) {
            old->Release();
        }
    }

    T* Detach() noexcept {
        T* p = ptr_;
        ptr_ = nullptr;
        return p;
    }

    void Attach(T* p) noexcept {
        Reset();
        ptr_ = p;
    }

    void Swap(ComPtr& other) noexcept {
        std::swap(ptr_, other.ptr_);
    }

    T* Get() const noexcept { return ptr_; }
    T** Put() noexcept {
        Reset();
        return &ptr_;
    }
    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

    template <typename Q>
    HRESULT As(ComPtr<Q>* out) const noexcept {
        if (!ptr_ || !out) return E_POINTER;
        return ptr_->QueryInterface(__uuidof(Q), reinterpret_cast<void**>(out->Put()));
    }

private:
    T* ptr_;
};

/** RAII wrapper for BSTR strings. */
class Bstr {
public:
    Bstr() noexcept : bstr_(nullptr) {}
    explicit Bstr(const wchar_t* s) noexcept : bstr_(s ? SysAllocString(s) : nullptr) {}
    explicit Bstr(const std::wstring& s) noexcept
        : bstr_(SysAllocStringLen(s.data(), static_cast<UINT>(s.size()))) {}
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;
    Bstr(Bstr&& o) noexcept : bstr_(o.bstr_) { o.bstr_ = nullptr; }
    Bstr& operator=(Bstr&& o) noexcept {
        if (this != &o) {
            Reset();
            bstr_ = o.bstr_;
            o.bstr_ = nullptr;
        }
        return *this;
    }
    ~Bstr() { Reset(); }

    void Reset() noexcept {
        if (bstr_) {
            SysFreeString(bstr_);
            bstr_ = nullptr;
        }
    }

    BSTR Get() const noexcept { return bstr_; }
    BSTR* Put() noexcept {
        Reset();
        return &bstr_;
    }
    std::wstring ToWString() const {
        if (!bstr_) return {};
        return std::wstring(bstr_, SysStringLen(bstr_));
    }

private:
    BSTR bstr_;
};

/** RAII wrapper for VARIANT. */
class Variant {
public:
    Variant() noexcept { VariantInit(&v_); }
    ~Variant() { VariantClear(&v_); }
    Variant(const Variant& other) {
        VariantInit(&v_);
        VariantCopy(&v_, &other.v_);
    }
    Variant& operator=(const Variant& other) {
        if (this != &other) {
            VariantClear(&v_);
            VariantCopy(&v_, &other.v_);
        }
        return *this;
    }
    Variant(Variant&& other) noexcept {
        v_ = other.v_;
        VariantInit(&other.v_);
    }
    Variant& operator=(Variant&& other) noexcept {
        if (this != &other) {
            VariantClear(&v_);
            v_ = other.v_;
            VariantInit(&other.v_);
        }
        return *this;
    }

    static Variant FromInt(int val) noexcept {
        Variant r;
        r.v_.vt = VT_I4;
        r.v_.lVal = val;
        return r;
    }

    static Variant FromDouble(double val) noexcept {
        Variant r;
        r.v_.vt = VT_R8;
        r.v_.dblVal = val;
        return r;
    }

    static Variant FromBool(bool val) noexcept {
        Variant r;
        r.v_.vt = VT_BOOL;
        r.v_.boolVal = val ? VARIANT_TRUE : VARIANT_FALSE;
        return r;
    }

    static Variant FromString(const wchar_t* s) noexcept {
        Variant r;
        r.v_.vt = VT_BSTR;
        r.v_.bstrVal = SysAllocString(s ? s : L"");
        return r;
    }

    static Variant FromString(const std::wstring& s) noexcept {
        return FromString(s.c_str());
    }

    static Variant FromDispatch(IDispatch* disp) noexcept {
        Variant r;
        if (disp) {
            r.v_.vt = VT_DISPATCH;
            r.v_.pdispVal = disp;
            disp->AddRef();
        } else {
            r.v_.vt = VT_EMPTY;
        }
        return r;
    }

    static Variant Missing() noexcept {
        Variant r;
        r.v_.vt = VT_ERROR;
        r.v_.scode = DISP_E_PARAMNOTFOUND;
        return r;
    }

    static Variant ByRefDouble(double* p) noexcept {
        Variant r;
        r.v_.vt = VT_R8 | VT_BYREF;
        r.v_.pdblVal = p;
        return r;
    }

    static Variant ByRefInt(LONG* p) noexcept {
        Variant r;
        r.v_.vt = VT_I4 | VT_BYREF;
        r.v_.plVal = p;
        return r;
    }

    static Variant ByRefBool(VARIANT_BOOL* p) noexcept {
        Variant r;
        r.v_.vt = VT_BOOL | VT_BYREF;
        r.v_.pboolVal = p;
        return r;
    }

    VARIANT* Raw() noexcept { return &v_; }
    const VARIANT* Raw() const noexcept { return &v_; }

    bool ToBool(bool fallback = false) const noexcept {
        if (v_.vt == VT_BOOL) return v_.boolVal != VARIANT_FALSE;
        VARIANT tmp;
        VariantInit(&tmp);
        if (SUCCEEDED(VariantChangeType(&tmp, &v_, 0, VT_BOOL))) {
            bool res = tmp.boolVal != VARIANT_FALSE;
            VariantClear(&tmp);
            return res;
        }
        return fallback;
    }

    int ToInt(int fallback = 0) const noexcept {
        if (v_.vt == VT_I4) return static_cast<int>(v_.lVal);
        VARIANT tmp;
        VariantInit(&tmp);
        if (SUCCEEDED(VariantChangeType(&tmp, &v_, 0, VT_I4))) {
            int res = static_cast<int>(tmp.lVal);
            VariantClear(&tmp);
            return res;
        }
        return fallback;
    }

    double ToDouble(double fallback = 0.0) const noexcept {
        if (v_.vt == VT_R8) return v_.dblVal;
        VARIANT tmp;
        VariantInit(&tmp);
        if (SUCCEEDED(VariantChangeType(&tmp, &v_, 0, VT_R8))) {
            double res = tmp.dblVal;
            VariantClear(&tmp);
            return res;
        }
        return fallback;
    }

    std::wstring ToWString() const {
        if (v_.vt == VT_BSTR && v_.bstrVal) {
            return std::wstring(v_.bstrVal, SysStringLen(v_.bstrVal));
        }
        VARIANT tmp;
        VariantInit(&tmp);
        if (SUCCEEDED(VariantChangeType(&tmp, &v_, 0, VT_BSTR)) && tmp.bstrVal) {
            std::wstring res(tmp.bstrVal, SysStringLen(tmp.bstrVal));
            VariantClear(&tmp);
            return res;
        }
        return {};
    }

    ComPtr<IDispatch> ToDispatch() const noexcept {
        if (v_.vt == VT_DISPATCH && v_.pdispVal) {
            return ComPtr<IDispatch>(v_.pdispVal, true);
        }
        if (v_.vt == VT_UNKNOWN && v_.punkVal) {
            ComPtr<IDispatch> d;
            v_.punkVal->QueryInterface(IID_IDispatch, reinterpret_cast<void**>(d.Put()));
            return d;
        }
        return nullptr;
    }

private:
    VARIANT v_;
};

/** Late-bound IDispatch invocation helper (version-independent across CorelDRAW 16..26+). */
inline HRESULT DispatchInvoke(
    IDispatch* disp,
    WORD flags,
    const wchar_t* name,
    std::initializer_list<Variant> args,
    Variant* out_result = nullptr) {
    if (!disp || !name) return E_POINTER;

    LPOLESTR member = const_cast<LPOLESTR>(name);
    DISPID dispid = DISPID_UNKNOWN;
    HRESULT hr = disp->GetIDsOfNames(IID_NULL, &member, 1, LOCALE_USER_DEFAULT, &dispid);
    if (FAILED(hr)) return hr;

    std::vector<VARIANT> rev_args(args.size());
    size_t idx = args.size();
    for (const auto& a : args) {
        --idx;
        rev_args[idx] = *a.Raw();
    }

    DISPPARAMS params{};
    params.cArgs = static_cast<UINT>(rev_args.size());
    params.rgvarg = rev_args.empty() ? nullptr : rev_args.data();

    DISPID dispid_propput = DISPID_PROPERTYPUT;
    if (flags & (DISPATCH_PROPERTYPUT | DISPATCH_PROPERTYPUTREF)) {
        params.cNamedArgs = 1;
        params.rgdispidNamedArgs = &dispid_propput;
    }

    VARIANT res;
    VariantInit(&res);
    EXCEPINFO excep{};
    UINT arg_err = 0;
    hr = disp->Invoke(
        dispid,
        IID_NULL,
        LOCALE_USER_DEFAULT,
        flags,
        &params,
        out_result ? &res : nullptr,
        &excep,
        &arg_err);

    if (excep.bstrDescription) SysFreeString(excep.bstrDescription);
    if (excep.bstrSource) SysFreeString(excep.bstrSource);
    if (excep.bstrHelpFile) SysFreeString(excep.bstrHelpFile);

    if (SUCCEEDED(hr) && out_result) {
        VariantClear(out_result->Raw());
        *out_result->Raw() = res;
    } else {
        VariantClear(&res);
    }
    return hr;
}

inline HRESULT CallMethod(
    IDispatch* disp,
    const wchar_t* name,
    std::initializer_list<Variant> args = {},
    Variant* out_result = nullptr) {
    return DispatchInvoke(disp, DISPATCH_METHOD, name, args, out_result);
}

inline HRESULT GetProp(
    IDispatch* disp,
    const wchar_t* name,
    Variant* out_result) {
    return DispatchInvoke(disp, DISPATCH_PROPERTYGET | DISPATCH_METHOD, name, {}, out_result);
}

inline HRESULT GetIndexedProp(
    IDispatch* disp,
    const wchar_t* name,
    const Variant& index,
    Variant* out_result) {
    return DispatchInvoke(disp, DISPATCH_PROPERTYGET | DISPATCH_METHOD, name, {index}, out_result);
}

inline HRESULT PutProp(
    IDispatch* disp,
    const wchar_t* name,
    const Variant& value) {
    return DispatchInvoke(disp, DISPATCH_PROPERTYPUT, name, {value}, nullptr);
}

inline HRESULT PutPropRef(
    IDispatch* disp,
    const wchar_t* name,
    const Variant& value) {
    return DispatchInvoke(disp, DISPATCH_PROPERTYPUTREF, name, {value}, nullptr);
}

inline ComPtr<IDispatch> GetDispatchProp(IDispatch* disp, const wchar_t* name) {
    Variant v;
    if (FAILED(GetProp(disp, name, &v))) return nullptr;
    return v.ToDispatch();
}

inline int GetIntProp(IDispatch* disp, const wchar_t* name, int fallback = 0) {
    Variant v;
    if (FAILED(GetProp(disp, name, &v))) return fallback;
    return v.ToInt(fallback);
}

inline double GetDoubleProp(IDispatch* disp, const wchar_t* name, double fallback = 0.0) {
    Variant v;
    if (FAILED(GetProp(disp, name, &v))) return fallback;
    return v.ToDouble(fallback);
}

inline bool GetBoolProp(IDispatch* disp, const wchar_t* name, bool fallback = false) {
    Variant v;
    if (FAILED(GetProp(disp, name, &v))) return fallback;
    return v.ToBool(fallback);
}

inline std::wstring GetStringProp(IDispatch* disp, const wchar_t* name) {
    Variant v;
    if (FAILED(GetProp(disp, name, &v))) return {};
    return v.ToWString();
}

}  // namespace corel_outline
