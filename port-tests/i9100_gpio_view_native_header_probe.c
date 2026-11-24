/* SPDX-License-Identifier: BSD-2-Clause */
/* C-mode single/double include probe for the public view header. */
#include "../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_gpio_view_native.h"
#include "../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_gpio_view_native.h"
int i9100_gpio_view_native_header_probe(void)
{
 struct i9100_gpio_view *v=0;
 int (*f)(struct i9100_peripheral_native *,const void *,uint32_t)=
  i9100_peripheral_native_span_check;
 return (v||f)?1:0;
}
