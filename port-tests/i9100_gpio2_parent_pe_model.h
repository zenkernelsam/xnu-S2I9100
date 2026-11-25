/* SPDX-License-Identifier: BSD-2-Clause
 * Host-only stub environment that lets the REAL staged AppleARMPE.cpp
 * (the R123/R124 PE integration patch applied to the unmodified
 * production file, hash-bound under _relay/rounds/R124/staged/) compile
 * VERBATIM as a complete translation unit on the host: no start-string
 * extraction, no macro-swapped start, the real source bytes are the
 * compiled operand. The minimal kernel class/function surface lives
 * here; the round-local mirror headers under
 * _relay/rounds/R124/pe-host/ (mach/, IOKit/, IOCPU.h, kern/, pexpert/)
 * only forward to this file so the PE TU's own includes resolve
 * unchanged. Every observable kernel-side effect (super::start,
 * registerService, removeProperty, IOLog, panic, populate_model_name)
 * is recorded through the pe_host_event/pe_host_logline sink defined
 * by the test TU, and the extern register hooks are supplied by the
 * test TU in the real legacy order. PE_parse_boot_argn is resolved to
 * the real atomic facade in the SEPARATE native model TU.
 * Never included by the ARM/XNU compiler. */
#ifndef I9100_GPIO2_PARENT_PE_MODEL_H
#define I9100_GPIO2_PARENT_PE_MODEL_H
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* test-TU event sink: every stub-side observable kernel effect and
 * every test-supplied extern hook records a tag in call order; the
 * IOLog text is stored verbatim for content assertions. */
extern "C" void pe_host_event(const char *tag);
extern "C" void pe_host_logline(const char *text);

typedef int32_t SInt32;
typedef int Boolean;
class OSObject {
public:
 virtual ~OSObject(){}
 virtual void free(){}
};
class OSDictionary: public OSObject {};
class OSData: public OSObject {
 const void *bytes_;unsigned len_;
public:
 OSData(const void *b,unsigned n):bytes_(b),len_(n){}
 const void *getBytesNoCopy()const{return bytes_;}
 unsigned getLength()const{return len_;}
};
class IORegistryPlane;
class IONVRAMController;
/* The platform self-registration mirrors the real contract closely
 * enough for the compiled TU: the platform expert marks itself as
 * IOService::getPlatform() inside its own start - the real
 * AppleARMPE::start asserts exactly that identity. */
class IOService: public OSObject {
 IOService *provider_;
public:
 IOService():provider_(0){}
 virtual bool init(OSDictionary *){return true;}
 virtual bool start(IOService *p){provider_=p;return true;}
 virtual void stop(IOService *){}
 virtual IOService *getProvider(){return provider_;}
 virtual OSObject *getProperty(const char *){return 0;}
 virtual void removeProperty(const char *)
 {pe_host_event("remove-property");}
 virtual void registerService(){pe_host_event("register-service");}
 virtual void publishResource(const char *)
 {pe_host_event("publish-resource");}
 static IOService *getPlatform();
};
inline IOService *&pe_platform_slot()
{static IOService *p=0;return p;}
inline IOService *IOService::getPlatform(){return pe_platform_slot();}
class IOPlatformExpert: public IOService {
public:
 bool init(OSDictionary *d){pe_host_event("pe-super-init");
  return IOService::init(d);}
 bool start(IOService *p){pe_platform_slot()=this;
  pe_host_event("pe-super-start");return IOService::start(p);}
 virtual bool getModelName(char *,int){return false;}
};
class IODTPlatformExpert: public IOPlatformExpert {};
class IONVRAMController: public IOService {};

/* OSMetaClass macros: the compiled TU only needs them to expand. The
 * host link never resolves a metaclass object. The Declare side still
 * has to provide the real contract the production TU relies on: the
 * super typedef for super:: qualified calls. AppleARMPE is the only
 * class declared through it inside this stub, so the typedef names
 * its real immediate parent. */
#define OSDeclareDefaultStructors(cls) \
 private:typedef IODTPlatformExpert super;public:
#define OSDefineMetaClassAndStructors(cls,supercls)

/* The REAL production AppleARMPE.h declares class AppleARMPE but its
 * include chain (mach_types -> IOPlatformExpert -> IODeviceTreeSupport
 * -> IOCPU) is pure kernel surface. The host compile pre-defines the
 * production header's own include guard (-D__AppleARMPlatform__AppleAR
 * MPE__) so the real header is a verified no-op inside the TU, and the
 * class declaration below is byte-identical to the production
 * declaration - the checker audits this block against the real
 * AppleARMPE.h bytes and any drift is a hard failure. */
class AppleARMPE:public IODTPlatformExpert {
    OSDeclareDefaultStructors(AppleARMPE);
 public:
    bool init(OSDictionary * propTable);
    IOService *probe(IOService * provider, SInt32 * score);
    bool start(IOService * provider);
    bool getMachineName(char *name, int maxLength);
    bool getModelName(char *name, int maxLength);
    const char *deleteList(void);
    const char *excludeList(void);
    void registerNVRAMController(IONVRAMController * caller);

};

/* <kern/debug.h> surface */
inline void panic(const char *fmt,...)
{char b[256];va_list ap;va_start(ap,fmt);
 vsnprintf(b,sizeof b,fmt,ap);va_end(ap);
 pe_host_event("panic");pe_host_logline(b);abort();}
/* <IOKit/IOLib.h> surface needed by the real TU */
inline void IOLog(const char *fmt,...)
{char b[256];va_list ap;va_start(ap,fmt);
 vsnprintf(b,sizeof b,fmt,ap);va_end(ap);
 pe_host_event("iolog");pe_host_logline(b);}
inline size_t strlcpy(char *dst,const char *src,size_t n)
{size_t l=strlen(src);
 if(n){size_t c=l<n-1?l:n-1;memcpy(dst,src,c);dst[c]=0;}
 return l;}

/* <pexpert/device_tree.h> + <pexpert/pexpert.h> surface */
typedef struct DTEntryOpaque *DTEntry;
extern "C" int PE_parse_boot_argn(const char *,void *,int);
extern "C" void populate_model_name(char *name);
extern const IORegistryPlane *gIODTPlane;
extern const char *gIODTModelKey;
/* <IOKit/IODeviceTreeSupport.h> / IOService-side constants */
static const char *kIOPlatformMapperPresentKey="IOPlatformMapperPresent";
#endif
