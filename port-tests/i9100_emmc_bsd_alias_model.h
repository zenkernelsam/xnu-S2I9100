/* R141 BSD+alias combination model harness glue.
 * Real verbatim compiled: patched IOMediaBSDClient control-flow slices,
 * i9100_emmc_alias.cpp, and validateMedia/sealData provider slices.
 * This header deliberately does NOT redefine devfs state or encoding: every
 * TU uses the single shared R141 bsd-fixture.h ABI. Host-only documented
 * boundaries remain devfs/devsw, native MMIO, notifier delivery, open-count
 * injection, and resource-service matching. */
#ifndef I9100_EMMC_BSD_ALIAS_MODEL_H
#define I9100_EMMC_BSD_ALIAS_MODEL_H
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cstdarg>
#include <cstdint>
#include <cassert>
typedef unsigned long vm_size_t;typedef int IOReturn;
#include "bsd-fixture.h"
#include "IOKit/IOLib.h"
#include "IOKit/storage/IOStorage.h"
#include "IOKit/storage/IOMedia.h"
#include "IOKit/storage/IOBlockStorageDriver.h"
#define S_IFBLK 060000
#define S_IFCHR 020000
#define DEVFS_BLOCK 1
#define DEVFS_CHAR 2
#define UID_ROOT 0
#define GID_OPERATOR 5
#define kIOMessageServiceIsTerminated 0x100
#define kIOBSDNameKey "BSD Name"
#define kIOBSDUnitKey "BSD Unit"
#define kIOBSDMajorKey "BSD Major"
#define kIOBSDMinorKey "BSD Minor"
typedef void *proc_t;
class AnchorTable;class MinorTable;struct MinorSlot;
#define OSMetaClassDeclareReservedUnused(x,n)
#define OSMetaClassDefineReservedUnused(x,n)
typedef unsigned IOStorageAccess;
#define super IOService
#define kMsgNoWhole    "%s: No whole media found for media \"%s\".\n", getName()
#define kMsgNoLocation "%s: No location is found for media \"%s\".\n", getName()
extern "C" void bzero(void *,size_t);
#define makedev(x,y) r141_makedev(x,y)
#define major(x) r141_major(x)
#define minor(x) r141_minor(x)
extern const void *gIOGeneralInterest;
template<typename T,typename U> static T min(T a,U b){return a<b?a:(T)b;}
struct bdevsw{void *d[8];};struct cdevsw{void *d[8];};
/* real geometry from audited GPT (research/I9100-INTERNAL-PARTITION-AUDIT-20261106) */
#define I9100_SYS_START_LBA 344064ULL
#define I9100_SYS_SECTORS 3145728ULL
#define I9100_DATA_START_LBA 3489792ULL
#define I9100_DATA_SECTORS 12582912ULL
#endif
