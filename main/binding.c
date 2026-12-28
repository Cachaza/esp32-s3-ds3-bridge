// SPDX-License-Identifier: AGPL-3.0-or-later
#include "binding.h"
#ifdef STUDIO_BINDING
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include <stddef.h>

binding_t studio_binding;
bool load_binding(void) {
    // The Studio installer reserves the final erase sector of this exact
    // factory partition. Never read a pairing record from a different layout.
    const esp_partition_t *factory=esp_partition_find_first(
        ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, "factory");
    if (!factory || factory->address!=0x10000 || factory->size!=0x100000 ||
        esp_partition_read(factory,0xff000,&studio_binding,sizeof(studio_binding))!=ESP_OK)
        return false;
    return valid_binding(&studio_binding,esp_rom_crc32_le(0,(const uint8_t *)&studio_binding,
                                                          offsetof(binding_t,crc)));
}
#endif
