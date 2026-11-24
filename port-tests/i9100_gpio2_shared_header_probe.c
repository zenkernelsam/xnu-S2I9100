#include "i9100_gpio2_shared.h"
#include "i9100_gpio2_shared.h"
int main(void)
{
 int (*prep)(unsigned)=i9100_gpio2_shared_prepare;
 int (*en)(struct i9100_gpio2_shared_ticket *,unsigned,unsigned)=
  i9100_gpio2_shared_enter;
 int (*lv)(struct i9100_gpio2_shared_ticket *)=i9100_gpio2_shared_leave;
 int (*st)(void)=i9100_gpio2_shared_state;
 struct i9100_gpio2_shared_ticket t={0,0,0,0,0,0,0};
 unsigned m=I9100_GSH_MODE_SD_ONLY+I9100_GSH_MODE_PARENT;
 unsigned ph=I9100_GSH_NEW+I9100_GSH_PREPARING+I9100_GSH_ON+
            I9100_GSH_LEGACY_OFF+I9100_GSH_FAILED;
 int rc=I9100_GSH_ARGUMENT+I9100_GSH_STATE+I9100_GSH_BUSY;
 return prep&&en&&lv&&st&&!t.self&&m&&ph&&rc?0:1;
}
