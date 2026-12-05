#include "inventory.h"
#include "module_store.h"
#include <string.h>

typedef struct { const char *name; int gpio; } pin_t;
typedef struct {
    const char *id, *model, *skill, *kind;
    pin_t pins[5];
} peripheral_t;
static const peripheral_t peripherals[] = {
    {"boot_button","espressif.devkitc.boot-button","device/devkitc-boot-button@2","gpio",{{"signal",0}}},
    {"rgb_led","espressif.devkitc.addressable-rgb","device/devkitc-rgb@2","rmt",{{"din",38}}},
    {"st7789_gmt020","gmt020.st7789","device/st7789-gmt020@1","spi",
        {{"sclk",12},{"mosi",11},{"cs",10},{"dc",4},{"reset",5}}},
    {"cam12_usb","cam12-720p-v2","device/cam12-usb@1","usb_host",{{"dm",19},{"dp",20}}},
};
static struct inventory_state { uint32_t revision,mask; } current={1,3};

void inventory_init(void)
{
    struct inventory_state saved;
    if (module_meta_get("inventory",&saved,sizeof(saved)) == ESP_OK && saved.revision &&
        (saved.mask & 3) == 3 && saved.mask <= 15) current=saved;
}

uint32_t inventory_revision(void) { return current.revision; }
uint32_t inventory_mask(void) { return current.mask; }

cJSON *inventory_peripherals(void)
{
    cJSON *list=cJSON_CreateArray();
    for (size_t i=0; i<sizeof(peripherals)/sizeof(peripherals[0]); i++) {
        if (!(current.mask & (1u<<i))) continue;
        const peripheral_t *entry=&peripherals[i];
        cJSON *p=cJSON_CreateObject();
        cJSON_AddItemToArray(list,p);
        cJSON_AddStringToObject(p,"instance_id",entry->id);
        cJSON_AddStringToObject(p,"slot",i<2 ? "onboard":"external");
        cJSON_AddStringToObject(p,"identity_source",i<2 ? "onboard" : "operator_configured");
        cJSON_AddStringToObject(p,"model_id",entry->model);
        cJSON_AddStringToObject(p,"hw_revision",i<2 ? "1.1" : (i==2 ? "GMT020-02-8P VER:1.21" : "V2"));
        cJSON_AddStringToObject(p,"skill_id",entry->skill);
        cJSON *b=cJSON_AddObjectToObject(p,"binding");
        cJSON_AddStringToObject(b,"kind",entry->kind);
        cJSON *signals=cJSON_AddObjectToObject(b,"signals");
        for (size_t j=0; j<5 && entry->pins[j].name; j++)
            cJSON_AddNumberToObject(cJSON_AddObjectToObject(signals,entry->pins[j].name),"gpio",entry->pins[j].gpio);
        if (i==2) {
            cJSON_AddStringToObject(b,"controller","SPI2_HOST");
            cJSON_AddStringToObject(b,"backlight","3V3");
            cJSON_AddNumberToObject(b,"width",240);
            cJSON_AddNumberToObject(b,"height",320);
        }
        if (i==3) {
            cJSON_AddStringToObject(b,"vbus","external_5v");
        }
    }
    return list;
}

bool inventory_apply(const cJSON *rev,const cJSON *ids,const char **error)
{
    *error="Invalid inventory revision or peripheral list";
    if (!cJSON_IsNumber(rev) || rev->valuedouble<1 || rev->valuedouble>UINT32_MAX ||
        rev->valuedouble!=(uint32_t)rev->valuedouble || !cJSON_IsArray(ids) || cJSON_GetArraySize(ids)>4) return false;
    uint32_t mask=0;
    const cJSON *id;
    cJSON_ArrayForEach(id,ids) {
        bool found=false;
        for (unsigned i=0; cJSON_IsString(id) && i<4; i++) {
            if (!strcmp(id->valuestring,peripherals[i].id) && !(mask & (1u<<i))) {
                mask |= 1u<<i;
                found=true;
                break;
            }
        }
        if (!found) return false;
    }
    if ((mask&3)!=3) return false;
    struct inventory_state next={(uint32_t)rev->valuedouble,mask};
    if (next.revision==current.revision && next.mask==current.mask) return true;
    if (next.revision<=current.revision) { *error="Inventory revision conflict"; return false; }
    if (module_meta_set("inventory",&next,sizeof(next))!=ESP_OK) { *error="Inventory persistence failed"; return false; }
    current=next;
    return true;
}
