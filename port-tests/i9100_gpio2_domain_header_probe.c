#include "i9100_gpio2_domain.h"
#include "i9100_gpio2_domain.h"
int main(void)
{
 int (*init)(struct i9100_gpio2_domain *,const struct i9100_gdom_io *,
             void *,unsigned,unsigned,unsigned,unsigned)=
  i9100_gpio2_domain_init;
 int (*en)(struct i9100_gpio2_domain *,unsigned)=i9100_gpio2_domain_enable;
 int (*fld)(struct i9100_gpio2_domain *,unsigned,unsigned,uint32_t,
            uint32_t,struct i9100_gdom_receipt *)=i9100_gpio2_domain_field;
 int (*rs)(struct i9100_gpio2_domain *)=i9100_gpio2_domain_reset;
 int (*sd)(struct i9100_gpio2_domain *)=i9100_gpio2_domain_shutdown;
 int (*st)(const struct i9100_gpio2_domain *,
           struct i9100_gdom_status *)=i9100_gpio2_domain_status;
 int (*ev)(unsigned,unsigned,unsigned,struct i9100_gdom_eval *)=
  i9100_gdom_eval;
 struct i9100_gdom_io io={0,0,0,0,0,0};
 int (*tok)(void *)=io.thread_ok;
 return init&&en&&fld&&rs&&sd&&st&&ev&&tok?0:1;
}
