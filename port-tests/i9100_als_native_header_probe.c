#include "i9100_als_native.h"
#include "i9100_als_native.h"
#include "i9100_gpio_view_native.h"
#include "i9100_gpio_view_native.h"
int main(void)
{
 int (*f)(struct i9100_peripheral_native *,const void *,uint32_t)=
  i9100_peripheral_native_span_check;
 return f?0:1;
}
