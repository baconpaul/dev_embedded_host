#include <clap/clap.h>
#include "clap/ext/draft/embedded-hardware.h"

int deh_header_check_c(void);

int deh_header_check_c(void)
{
    return (int)sizeof(clap_embedded_hardware_element_info_t);
}
