#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "antenna_runtime.h"
#include "cJSON.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_psram.h"
#include "esp_timer.h"
#include "psa/crypto.h"
#include "private_provision.h"
#include "relay_transport.h"

#define ID_CAP 96
#define CHUNK_SIZE 4096
#define MAX_BLOB (1024 * 1024)
#define MAX_INPUTS 4
#define MAX_CHANNELS 4
#define EVENT_QUEUE 16
#define BUILD_PROFILE "antenna-s3-build@1"
#define HOST_ABI "antenna-host@1"
#define INVENTORY_REVISION 1
#define HEADER_SIZE 21

static const char *TAG = "protocol";
static char boot_id[37], deployment[ID_CAP], artifact[ID_CAP], active_hash[65];
static bool welcomed;

typedef struct {
    bool ready, elf;
    char transfer[37], id[ID_CAP], job[ID_CAP], dep[ID_CAP], hash[65];
    uint8_t uuid[16], *data;
    size_t size, offset;
    int64_t updated;
} blob_t;
static blob_t blobs[MAX_INPUTS + 1], *receiving;

typedef struct {
    char id[37], name[ID_CAP];
    uint8_t uuid[16];
    uint32_t in_seq, out_seq;
    antenna_channel_policy_t policy;
} channel_t;
static channel_t channels[MAX_CHANNELS];

typedef struct {
    char transfer[37], object[45], job[ID_CAP], dep[ID_CAP];
    uint8_t uuid[16];
    antenna_reply_t reply;
    bool accepted;
    size_t offset;
    int64_t updated;
} output_t;
static output_t outgoing;
static char *events[EVENT_QUEUE];
static uint32_t event_num;
static int64_t next_event_send;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static const cJSON *field(const cJSON *obj, const char *name) { return cJSON_GetObjectItemCaseSensitive(obj, name); }
static const char *str(const cJSON *obj, const char *name)
{
    const cJSON *f = field(obj, name);
    return cJSON_IsString(f) ? f->valuestring : "";
}
static bool copy_id(char *dest, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n == 0 || n >= cap) return false;
    memcpy(dest, src, n + 1);
    return true;
}
static void uuid_text(const uint8_t raw[16], char text[37])
{
    static const char hex[] = "0123456789abcdef";
    size_t j = 0;
    for (size_t i = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10) text[j++] = '-';
        text[j++] = hex[raw[i] >> 4];
        text[j++] = hex[raw[i] & 15];
    }
    text[j] = 0;
}
static void make_uuid(uint8_t raw[16], char text[37])
{
    esp_fill_random(raw, 16);
    raw[6] = (raw[6] & 15) | 0x40;
    raw[8] = (raw[8] & 63) | 0x80;
    uuid_text(raw, text);
}
static int nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}
static bool parse_uuid(const char *text, uint8_t raw[16])
{
    if (strlen(text) != 36) return false;
    size_t j = 0;
    for (size_t i = 0; i < 16; i++) {
        if ((i == 4 || i == 6 || i == 8 || i == 10) && text[j++] != '-') return false;
        int a = nibble(text[j++]), b = nibble(text[j++]);
        if (a < 0 || b < 0) return false;
        raw[i] = (a << 4) | b;
    }
    return true;
}
static bool digest(const void *data, size_t len, char text[65])
{
    uint8_t hash[32];
    size_t actual = 0;
    if (psa_hash_compute(PSA_ALG_SHA_256, len ? data : (const uint8_t *)"", len, hash,
                         sizeof(hash), &actual) != PSA_SUCCESS || actual != sizeof(hash)) return false;
    for (size_t i = 0; i < sizeof(hash); i++) snprintf(text + 2*i, 3, "%02x", hash[i]);
    return true;
}
static cJSON *message(const char *type)
{
    cJSON *m = cJSON_CreateObject();
    cJSON_AddNumberToObject(m, "v", 1);
    cJSON_AddStringToObject(m, "type", type);
    return m;
}
static void send_message(cJSON *m)
{
    char *s = cJSON_PrintUnformatted(m);
    if (s) relay_send(false, s, strlen(s));
    else relay_disconnect();
    cJSON_free(s);
    cJSON_Delete(m);
}
static void add_error(cJSON *m, const char *code, const char *reason)
{
    cJSON *e = cJSON_AddObjectToObject(m, "error");
    cJSON_AddStringToObject(e, "code", code);
    cJSON_AddStringToObject(e, "message", reason);
}
static void add_manifest(cJSON *m)
{
    const char *description = antenna_runtime_manifest();
    cJSON *manifest = description ? cJSON_Parse(description) : NULL;
    const char *names[] = {"operations", "channels"};
    for (size_t i = 0; i < 2; i++) {
        cJSON *v = cJSON_DetachItemFromObjectCaseSensitive(manifest, names[i]);
        cJSON_AddItemToObject(m, names[i], v ? v : cJSON_CreateArray());
    }
    cJSON_Delete(manifest);
}
static cJSON *active(void)
{
    if (!*deployment) return cJSON_CreateNull();
    cJSON *m = cJSON_CreateObject();
    cJSON_AddStringToObject(m, "deployment_id", deployment);
    cJSON_AddStringToObject(m, "artifact_id", artifact);
    cJSON_AddStringToObject(m, "sha256", active_hash);
    add_manifest(m);
    return m;
}
static cJSON *add_metrics(cJSON *m)
{
    uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    cJSON *s = cJSON_AddObjectToObject(m,"metrics");
    cJSON_AddNumberToObject(s,"free_internal_bytes",heap_caps_get_free_size(caps));
    cJSON_AddNumberToObject(s,"min_internal_bytes",heap_caps_get_minimum_free_size(caps));
    cJSON_AddNumberToObject(s,"largest_internal_bytes",heap_caps_get_largest_free_block(caps));
    cJSON_AddNumberToObject(s,"free_psram_bytes",heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    return s;
}
static void hello(void)
{
    cJSON *m = message("hello");
    cJSON_AddStringToObject(m, "device_id", ANTENNA_DEVICE_ID);
    cJSON_AddStringToObject(m, "boot_id", boot_id);
    cJSON_AddStringToObject(m, "target", "esp32s3");
    cJSON_AddStringToObject(m, "board_profile", "esp32s3-devkitc-1-n16r8@1.1");
    cJSON_AddStringToObject(m, "build_profile", BUILD_PROFILE);
    cJSON_AddStringToObject(m, "host_abi", HOST_ABI);
    cJSON_AddNumberToObject(m, "inventory_revision", INVENTORY_REVISION);
    cJSON_AddStringToObject(m, "identity_source", "static_config");
    cJSON_AddStringToObject(cJSON_AddObjectToObject(m, "skill_ids"), "platform", "platform/" BUILD_PROFILE);
    cJSON *list = cJSON_AddArrayToObject(m, "peripherals");
    const struct { const char *id, *model, *skill, *kind, *signal; int pin; } wiring[] = {
        {"boot_button", "espressif.devkitc.boot-button", "device/devkitc-boot-button@1", "gpio", "signal", 0},
        {"rgb_led", "espressif.devkitc.addressable-rgb", "device/devkitc-rgb@1", "rmt", "din", 38},
    };
    for (size_t i = 0; i < sizeof(wiring)/sizeof(wiring[0]); i++) {
        cJSON *p = cJSON_CreateObject();
        cJSON_AddItemToArray(list, p);
        cJSON_AddStringToObject(p, "instance_id", wiring[i].id);
        cJSON_AddStringToObject(p, "slot", "onboard");
        cJSON_AddStringToObject(p, "model_id", wiring[i].model);
        cJSON_AddStringToObject(p, "hw_revision", "1.1");
        cJSON_AddStringToObject(p, "skill_id", wiring[i].skill);
        cJSON *b = cJSON_AddObjectToObject(p, "binding");
        cJSON_AddStringToObject(b, "kind", wiring[i].kind);
        cJSON *s = cJSON_AddObjectToObject(b, "signals");
        cJSON_AddNumberToObject(cJSON_AddObjectToObject(s, wiring[i].signal), "gpio", wiring[i].pin);
    }
    cJSON_AddItemToObject(m, "active_deployment", active());
    cJSON *limits = cJSON_AddObjectToObject(m, "limits");
    cJSON_AddNumberToObject(limits, "max_blob_bytes", MAX_BLOB);
    cJSON_AddNumberToObject(limits, "max_chunk_bytes", CHUNK_SIZE);
    cJSON_AddNumberToObject(limits, "max_inputs", MAX_INPUTS);
    cJSON *metrics = add_metrics(m);
    uint32_t flash_bytes = 0;
    if (esp_flash_get_physical_size(NULL,&flash_bytes) == ESP_OK)
        cJSON_AddNumberToObject(metrics,"flash_bytes",flash_bytes);
    cJSON_AddNumberToObject(metrics,"psram_bytes",esp_psram_get_size());
    cJSON_AddNumberToObject(metrics,"cpu_mhz",CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
    send_message(m);
}

static void drop_blob(blob_t *b)
{
    if (b == receiving) receiving = NULL;
    free(b->data);
    *b = (blob_t){0};
}
static void blob_status(const char *id, const char *type, const char *error)
{
    cJSON *m = message(type);
    cJSON_AddStringToObject(m, "transfer_id", id);
    if (error) add_error(m, "BLOB_FAILED", error);
    send_message(m);
}
static void finish_blob(blob_t *b)
{
    char actual[65];
    if (!digest(b->data, b->size, actual) || strcmp(actual, b->hash)) {
        blob_status(b->transfer, "blob.error", "SHA-256 mismatch");
        drop_blob(b);
        return;
    }
    b->ready = true;
    receiving = NULL;
    blob_status(b->transfer, "blob.ready", NULL);
}
static void begin_blob(const cJSON *m)
{
    const char *id = str(m, "transfer_id"), *purpose = str(m, "purpose");
    const cJSON *z = field(m, "size_bytes");
    bool elf = strcmp(purpose, "elf") == 0;
    uint8_t raw[16];
    if (receiving || !parse_uuid(id, raw) || !cJSON_IsNumber(z) || z->valuedouble < 0 ||
        z->valuedouble > MAX_BLOB || z->valuedouble != z->valueint ||
        (!elf && (strcmp(purpose, "input") || !*deployment || strcmp(str(m,"deployment_id"),deployment)))) {
        blob_status(id, "blob.error", "Invalid transfer limits, purpose, or deployment");
        return;
    }
    blob_t *b = NULL;
    size_t reserved = 0;
    for (size_t i = 0; i < MAX_INPUTS + 1; i++) {
        if (blobs[i].data) reserved += blobs[i].size;
        else if (!b && ((i == MAX_INPUTS) == elf)) b = &blobs[i];
    }
    if (!b || reserved + (size_t)z->valueint > 2 * MAX_BLOB) {
        blob_status(id, "blob.error", "Object staging area full");
        return;
    }
    if (!copy_id(b->id,sizeof(b->id),str(m,"object_id")) ||
        !copy_id(b->job,sizeof(b->job),str(m,"job_id")) ||
        !copy_id(b->dep,sizeof(b->dep),str(m,"deployment_id")) ||
        !copy_id(b->hash,sizeof(b->hash),str(m,"sha256")) || strlen(b->hash) != 64) {
        blob_status(id, "blob.error", "Invalid object metadata");
        drop_blob(b);
        return;
    }
    b->size = (size_t)z->valueint;
    b->data = heap_caps_malloc(b->size ? b->size : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!b->data) {
        blob_status(id, "blob.error", "Not enough PSRAM");
        drop_blob(b);
        return;
    }
    memcpy(b->uuid,raw,sizeof(raw));
    strcpy(b->transfer, id);
    b->updated = now_ms();
    b->elf = elf;
    receiving = b;
    blob_status(id, "blob.accept", NULL);
    if (b->size == 0) finish_blob(b);
}
static bool binary_send(uint8_t kind, const uint8_t uuid[16], uint32_t offset,
                        const uint8_t *data, size_t size)
{
    if (size > CHUNK_SIZE) return false;
    uint8_t *frame = malloc(HEADER_SIZE + size);
    if (!frame) return false;
    frame[0] = kind;
    memcpy(frame + 1, uuid, 16);
    for (size_t i = 0; i < 4; i++) frame[17+i] = offset >> (24 - 8*i);
    if (size) memcpy(frame + HEADER_SIZE, data, size);
    bool ok = relay_send(true, frame, HEADER_SIZE + size);
    free(frame);
    return ok;
}
static void close_channel(channel_t *ch, bool notify)
{
    if (notify) {
        cJSON *m = message("channel.close");
        cJSON_AddStringToObject(m, "channel_id", ch->id);
        send_message(m);
    }
    antenna_runtime_channel(ch->name, ANTENNA_CHANNEL_CLOSE, NULL, 0);
    *ch = (channel_t){0};
}
static void receive_binary(const uint8_t *data, size_t len)
{
    if (len < HEADER_SIZE || len > HEADER_SIZE + CHUNK_SIZE) { relay_disconnect(); return; }
    uint32_t off = 0;
    for (size_t i = 17; i < HEADER_SIZE; i++) off = (off << 8) | data[i];
    size_t size = len - HEADER_SIZE;
    if (data[0] == 1) {
        blob_t *b = receiving;
        if (!b || memcmp(b->uuid, data + 1, 16)) { relay_disconnect(); return; }
        if (!size || off != b->offset || size > b->size - b->offset) {
            blob_status(b->transfer, "blob.error", "Invalid block offset or length");
            drop_blob(b);
            return;
        }
        memcpy(b->data + b->offset, data + HEADER_SIZE, size);
        b->offset += size;
        b->updated = now_ms();
        if (b->offset == b->size) finish_blob(b);
    } else if (data[0] == 2) {
        for (size_t i = 0; i < MAX_CHANNELS; i++) {
            channel_t *ch = &channels[i];
            if (*ch->id && !memcmp(ch->uuid, data + 1, 16)) {
                if (!ch->policy.receive || size > ch->policy.max_frame_bytes ||
                    off != ch->in_seq++ || antenna_runtime_channel(ch->name, ANTENNA_CHANNEL_DATA,
                                                                   data + HEADER_SIZE, size))
                    close_channel(ch, true);
                return;
            }
        }
    } else relay_disconnect();
}
static void deploy(const cJSON *m)
{
    int64_t start = now_ms();
    cJSON *r = message("deploy.result");
    const char *new_dep = str(m,"deployment_id"), *job = str(m,"job_id");
    cJSON_AddStringToObject(r, "job_id", job);
    cJSON_AddStringToObject(r, "deployment_id", new_dep);
    blob_t *b = &blobs[MAX_INPUTS];
    const cJSON *expected = field(m,"expected_active");
    char error[128] = "Invalid deployment metadata";
    const char *code = "INVALID_DEPLOYMENT";
    bool success = false;
    if (!cJSON_IsNumber(field(m,"inventory_revision")) ||
        field(m,"inventory_revision")->valuedouble != INVENTORY_REVISION) {
        code = "INVENTORY_CHANGED"; strcpy(error,"Inventory revision changed");
    } else if ((*deployment && (!expected || !cJSON_IsString(expected) || strcmp(deployment, expected->valuestring))) ||
               (!*deployment && !cJSON_IsNull(expected))) {
        code = "STALE_DEPLOYMENT"; strcpy(error,"Active deployment changed");
    } else if (strcmp(str(m,"target"),"esp32s3") || strcmp(str(m,"build_profile"),BUILD_PROFILE) ||
               strcmp(str(m,"host_abi"),HOST_ABI)) {
        code = "INCOMPATIBLE_ARTIFACT"; strcpy(error,"Target, ABI or build profile mismatch");
    } else if (b->ready && !strcmp(b->dep,new_dep) && !strcmp(b->job,job) &&
               !strcmp(b->id,str(m,"artifact_id")) && !strcmp(b->hash,str(m,"sha256"))) {
        for (size_t i = 0; i < MAX_CHANNELS; i++) if (*channels[i].id) close_channel(&channels[i], true);
        code = "LOAD_FAILED";
        success = antenna_runtime_deploy(b->data,b->size,error,sizeof(error)) == 0;
        if (success) {
            strcpy(deployment,b->dep);
            strcpy(artifact,b->id);
            strcpy(active_hash,b->hash);
        } else if (!antenna_runtime_manifest()) {
            deployment[0] = artifact[0] = active_hash[0] = 0;
        }
    }
    if (b->data && !strcmp(b->job,job)) drop_blob(b);
    cJSON_AddBoolToObject(r, "ok", success);
    if (success) add_manifest(r);
    else {
        add_error(r,code,error);
        cJSON_AddItemToObject(r,"active_deployment",active());
    }
    ESP_LOGI(TAG, "Deployment %s %s; min internal %u, largest %u", new_dep,
             success ? "active" : error,
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(add_metrics(r),"load_ms",now_ms()-start);
    send_message(r);
}
static void call_result(const char *job, const char *dep, const char *value, const char *output,
                        const char *code, const char *reason)
{
    cJSON *r = message("app.result");
    cJSON_AddStringToObject(r,"job_id",job);
    cJSON_AddStringToObject(r,"deployment_id",dep);
    cJSON_AddBoolToObject(r,"ok",!code);
    if (code) add_error(r,code,reason);
    else {
        cJSON *v = value ? cJSON_Parse(value) : NULL;
        cJSON_AddItemToObject(r,"value",v ? v : cJSON_CreateNull());
        cJSON *ids = cJSON_AddArrayToObject(r,"output_ids");
        if (output) cJSON_AddItemToArray(ids,cJSON_CreateString(output));
    }
    send_message(r);
}
static bool begin_output(const char *job, antenna_reply_t *reply)
{
    char hash[65], suffix[37];
    uint8_t object_uuid[16];
    if (reply->output_size > MAX_BLOB || !digest(reply->output_data,reply->output_size,hash) ||
        !copy_id(outgoing.job,sizeof(outgoing.job),job)) return false;
    strcpy(outgoing.dep,deployment);
    outgoing.reply = *reply;
    *reply = (antenna_reply_t){0};
    make_uuid(outgoing.uuid,outgoing.transfer);
    make_uuid(object_uuid,suffix);
    snprintf(outgoing.object,sizeof(outgoing.object),"out-%s",suffix);
    outgoing.updated = now_ms();
    cJSON *m = message("blob.begin");
    cJSON_AddStringToObject(m,"transfer_id",outgoing.transfer);
    cJSON_AddStringToObject(m,"purpose","output");
    cJSON_AddStringToObject(m,"object_id",outgoing.object);
    cJSON_AddStringToObject(m,"job_id",job);
    cJSON_AddStringToObject(m,"deployment_id",deployment);
    cJSON_AddStringToObject(m,"sha256",hash);
    cJSON_AddStringToObject(m,"media_type",outgoing.reply.output_media_type);
    cJSON_AddNumberToObject(m,"size_bytes",outgoing.reply.output_size);
    send_message(m);
    return true;
}
static void end_output(bool success, const char *reason)
{
    call_result(outgoing.job,outgoing.dep,outgoing.reply.value_json,outgoing.object,
                success ? NULL : "OUTPUT_FAILED",reason);
    antenna_runtime_reply_free(&outgoing.reply);
    outgoing = (output_t){0};
}
static void invoke(const cJSON *m)
{
    const char *job = str(m,"job_id"), *dep = str(m,"deployment_id");
    const cJSON *ids = field(m,"input_ids"), *args = field(m,"arguments");
    int count = cJSON_GetArraySize(ids);
    const char *code = NULL, *reason = NULL;
    antenna_buffer_t inputs[MAX_INPUTS] = {0};
    antenna_reply_t reply = {0};
    if (!*deployment || strcmp(deployment,dep)) {
        code = "STALE_DEPLOYMENT"; reason = "Requested deployment is inactive";
    } else if (*outgoing.transfer || (ids && !cJSON_IsArray(ids)) || count > MAX_INPUTS ||
               !cJSON_IsObject(args) || !*job || strlen(job) >= ID_CAP) {
        code = "INVALID_INVOCATION"; reason = "Invalid inputs, arguments or job state";
    }
    for (int i = 0; !code && i < count; i++) {
        const cJSON *id = cJSON_GetArrayItem(ids,i);
        for (size_t j = 0; cJSON_IsString(id) && j < MAX_INPUTS; j++) {
            blob_t *b = &blobs[j];
            if (b->ready && !strcmp(b->id,id->valuestring) && !strcmp(b->dep,dep) && !strcmp(b->job,job)) {
                inputs[i] = (antenna_buffer_t){.data=b->data,.size=b->size};
                break;
            }
        }
        if (!inputs[i].data) { code = "INPUT_MISSING"; reason = "Input object is not ready"; }
    }
    if (!code) {
        char *json = cJSON_PrintUnformatted(args);
        if (!json || antenna_runtime_invoke(str(m,"operation"),json,inputs,count,&reply)) {
            code = "INVOKE_FAILED"; reason = *reply.error ? reply.error : "Module rejected invocation";
        }
        cJSON_free(json);
    }
    bool pending = false;
    if (!code && *reply.output_media_type) {
        pending = begin_output(job,&reply);
        if (!pending) { code = "OUTPUT_FAILED"; reason = "Output exceeds negotiated limits"; }
    }
    if (!pending) call_result(job,dep,reply.value_json,NULL,code,reason);
    antenna_runtime_reply_free(&reply);
    for (size_t i = 0; i < MAX_INPUTS; i++)
        if (blobs[i].data && !strcmp(blobs[i].job,job)) drop_blob(&blobs[i]);
}

static void open_channel(const cJSON *m)
{
    const char *id = str(m,"channel_id"), *name = str(m,"channel_name");
    channel_t *slot = NULL;
    uint8_t uuid[16];
    bool ok = *deployment && !strcmp(str(m,"deployment_id"),deployment) &&
              *name && strlen(name) < ID_CAP && parse_uuid(id,uuid);
    for (size_t i = 0; i < MAX_CHANNELS; i++) {
        if (!*channels[i].id && !slot) slot = &channels[i];
        else if (!strcmp(id,channels[i].id) || !strcmp(name,channels[i].name)) ok = false;
    }
    if (ok && slot && antenna_runtime_channel_policy(name,&slot->policy)) {
        strcpy(slot->id,id);
        strcpy(slot->name,name);
        memcpy(slot->uuid,uuid,16);
        ok = antenna_runtime_channel(name,ANTENNA_CHANNEL_OPEN,NULL,0) == 0;
        if (!ok) *slot = (channel_t){0};
    } else ok = false;
    cJSON *r = message("channel.opened");
    cJSON_AddStringToObject(r,"channel_id",id);
    cJSON_AddBoolToObject(r,"ok",ok);
    if (!ok) add_error(r,"CHANNEL_REJECTED","Unavailable channel or stale deployment");
    send_message(r);
}

/* Modules can retry a full slot. A declared drop_oldest channel keeps the
 * latest sample. No module callback waits for the network. */
typedef struct {
    char channel_id[37];
    uint8_t *data;
    size_t len;
} pending_frame_t;
static pending_frame_t frames[MAX_CHANNELS];
static int queue_frame(const char *name, const uint8_t *data, size_t size)
{
    if (size > CHUNK_SIZE || (!data && size)) return -EINVAL;
    for (size_t i = 0; i < MAX_CHANNELS; i++) {
        if (!*channels[i].id || strcmp(channels[i].name,name)) continue;
        if (!channels[i].policy.send) return -EACCES;
        if (size > channels[i].policy.max_frame_bytes) return -EMSGSIZE;
        if (frames[i].data && !strcmp(frames[i].channel_id,channels[i].id) &&
            !channels[i].policy.drop_oldest) return -EAGAIN;
        uint8_t *next = realloc(frames[i].data, size ? size : 1);
        if (!next) return -ENOMEM;
        frames[i].data = next;
        frames[i].len = size;
        strcpy(frames[i].channel_id,channels[i].id);
        if (size) memcpy(next,data,size);
        return 0;
    }
    return -ENOENT;
}
static int record_event(const char *name, const char *payload_json)
{
    if (!*deployment || !*name || !payload_json || strlen(payload_json) > 4096) return -1;
    size_t pos = 0;
    while (pos < EVENT_QUEUE && events[pos]) pos++;
    if (pos == EVENT_QUEUE) return -1;
    cJSON *payload = cJSON_Parse(payload_json);
    if (!payload) return -1;
    cJSON *e = message("app.event");
    char id[58];
    snprintf(id,sizeof(id),"%s:%" PRIu32,boot_id,++event_num);
    cJSON_AddStringToObject(e,"event_id",id);
    cJSON_AddStringToObject(e,"deployment_id",deployment);
    cJSON_AddStringToObject(e,"name",name);
    cJSON_AddNumberToObject(e,"uptime_ms",(double)now_ms());
    cJSON_AddItemToObject(e,"payload",payload);
    cJSON_AddArrayToObject(e,"output_ids");
    events[pos] = cJSON_PrintUnformatted(e);
    cJSON_Delete(e);
    if (!events[pos]) return -1;
    next_event_send = 0;
    return 0;
}
static void ack_event(const char *id)
{
    for (size_t i = 0; i < EVENT_QUEUE; i++) {
        if (!events[i]) continue;
        cJSON *m = cJSON_Parse(events[i]);
        bool matches = m && strcmp(str(m,"event_id"),id) == 0;
        cJSON_Delete(m);
        if (matches) { cJSON_free(events[i]); events[i] = NULL; return; }
    }
}
void device_protocol_init(void)
{
    uint8_t uuid[16];
    make_uuid(uuid,boot_id);
    ESP_LOGI(TAG, "Device %s boot_id=%s", ANTENNA_DEVICE_ID, boot_id);
    const antenna_runtime_hooks_t hooks = {.event=record_event,.channel_send=queue_frame};
    ESP_ERROR_CHECK(psa_crypto_init() == PSA_SUCCESS ? ESP_OK : ESP_FAIL);
    ESP_ERROR_CHECK(antenna_runtime_init(&hooks) == 0 ? ESP_OK : ESP_FAIL);
}
void device_protocol_online(void)
{
    welcomed = false;
    hello();
}
void device_protocol_offline(void)
{
    welcomed = false;
    for (size_t i = 0; i < MAX_INPUTS + 1; i++) drop_blob(&blobs[i]);
    for (size_t i = 0; i < MAX_CHANNELS; i++) {
        if (*channels[i].id) close_channel(&channels[i],false);
        free(frames[i].data);
        frames[i] = (pending_frame_t){0};
    }
    antenna_runtime_reply_free(&outgoing.reply);
    outgoing = (output_t){0};
    next_event_send = 0;
}

void device_protocol_receive(bool binary, const uint8_t *data, size_t len)
{
    if (binary) {
        if (welcomed) receive_binary(data,len);
        else relay_disconnect();
        return;
    }
    cJSON *m = cJSON_ParseWithLengthOpts((const char *)data,len+1,NULL,true);
    if (!m || !cJSON_IsNumber(field(m,"v")) || field(m,"v")->valuedouble != 1) {
        cJSON_Delete(m);
        relay_disconnect();
        return;
    }
    const char *type = str(m,"type");
    if (!strcmp(type,"welcome")) {
        welcomed = true;
        next_event_send = 0;
        ESP_LOGI(TAG, "Relay accepted device %s", ANTENNA_DEVICE_ID);
    } else if (!welcomed) relay_disconnect();
    else if (!strcmp(type,"blob.begin")) begin_blob(m);
    else if (!strcmp(type,"deploy.begin")) deploy(m);
    else if (!strcmp(type,"app.invoke")) invoke(m);
    else if (!strcmp(type,"channel.open")) open_channel(m);
    else if (!strcmp(type,"event.ack")) ack_event(str(m,"event_id"));
    else if (!strcmp(type,"channel.close")) {
        for (size_t i = 0; i < MAX_CHANNELS; i++)
            if (*channels[i].id && !strcmp(channels[i].id,str(m,"channel_id"))) close_channel(&channels[i],false);
    } else if (*outgoing.transfer && !strcmp(str(m,"transfer_id"),outgoing.transfer)) {
        if (!strcmp(type,"blob.accept")) { outgoing.accepted = true; outgoing.updated = now_ms(); }
        else if (!strcmp(type,"blob.ready") && outgoing.accepted && outgoing.offset == outgoing.reply.output_size)
            end_output(true,NULL);
        else if (!strcmp(type,"blob.error")) end_output(false,"Relay rejected output");
    }
    cJSON_Delete(m);
}

void device_protocol_tick(void)
{
    antenna_runtime_tick();
    if (!welcomed) return;
    int64_t now = now_ms();
    if (now >= next_event_send) {
        for (size_t i = 0; i < EVENT_QUEUE; i++)
            if (events[i]) relay_send(false,events[i],strlen(events[i]));
        next_event_send = now + 5000;
    }
    for (size_t i = 0; i < MAX_INPUTS + 1; i++) {
        blob_t *b = &blobs[i];
        if (b->data && now - b->updated > 30000) {
            if (!b->ready) blob_status(b->transfer,"blob.error","Transfer timeout");
            drop_blob(b);
        }
    }
    if (*outgoing.transfer) {
        if (now - outgoing.updated > 30000) end_output(false,"Output transfer timeout");
        else if (outgoing.accepted && outgoing.offset < outgoing.reply.output_size) {
            size_t n = outgoing.reply.output_size - outgoing.offset;
            if (n > CHUNK_SIZE) n = CHUNK_SIZE;
            if (binary_send(1,outgoing.uuid,outgoing.offset,outgoing.reply.output_data + outgoing.offset,n)) {
                outgoing.offset += n;
                outgoing.updated = now;
            }
        }
    }
    for (size_t i = 0; i < MAX_CHANNELS; i++) {
        pending_frame_t *p = &frames[i];
        if (!p->data) continue;
        if (*channels[i].id && !strcmp(channels[i].id,p->channel_id)) {
            if (!binary_send(2,channels[i].uuid,channels[i].out_seq,p->data,p->len)) continue;
            channels[i].out_seq++;
        }
        free(p->data);
        *p = (pending_frame_t){0};
    }
}
