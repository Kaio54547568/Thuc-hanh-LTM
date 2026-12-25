#include "protocol.h"
#include <stdlib.h>
#include <string.h>
int stream_feed(Stream *s, const void *bytes, size_t n) {
    if (n > STREAM_CAP - s->size) return -1;
    memcpy(s->data + s->size, bytes, n); s->size += n; return 0;
}
int stream_next(Stream *s, cJSON **j) {
    *j = NULL;
    if (s->size < 4) return 0;
    uint32_t n; memcpy(&n, s->data, 4); n = ntohl(n);
    if (!n || n > FRAME_MAX) return -1;
    if (s->size < n + 4) return 0;
    char body[FRAME_MAX + 1]; memcpy(body, s->data + 4, n); body[n] = 0;
    const char *end = NULL;
    *j = cJSON_ParseWithLengthOpts(body, n + 1, &end, 1);
    if (!*j || !cJSON_IsObject(*j) || end != body + n) { cJSON_Delete(*j); *j = NULL; return -1; }
    memmove(s->data, s->data + n + 4, s->size - n - 4); s->size -= n + 4;
    return 1;
}
int stream_queue(Stream *s, const cJSON *j) {
    char *body = cJSON_PrintUnformatted(j);
    if (!body) return -1;
    size_t len = strlen(body);
    if (!len || len > FRAME_MAX || len + 4 > STREAM_CAP - s->size) { free(body); return -1; }
    uint32_t n = htonl((uint32_t)len);
    stream_feed(s, &n, 4); stream_feed(s, body, len); free(body); return 0;
}
int stream_flush(Stream *s, socket_t fd) {
    while (s->size) {
        int n = net_send(fd, s->data, s->size);
        if (n < 0) return net_would_block() ? 0 : -1;
        if (!n) return -1;
        memmove(s->data, s->data + n, s->size - (size_t)n); s->size -= (size_t)n;
    }
    return 0;
}
const char *json_string(const cJSON *j, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(j, key);
    return cJSON_IsString(v) ? v->valuestring : "";
}
cJSON *message(const char *type) {
    cJSON *j = cJSON_CreateObject(); cJSON_AddStringToObject(j, "type", type); return j;
}
static int bounded_string(const cJSON *j,const char *key,size_t min,size_t max){
    const cJSON *v=cJSON_GetObjectItemCaseSensitive(j,key);
    return cJSON_IsString(v) && strlen(v->valuestring)>=min && strlen(v->valuestring)<=max;
}
const char *protocol_validate_request(const cJSON *req){
    if(!cJSON_IsObject(req))return "BAD_REQUEST";
    /* Duplicate keys are ambiguous across JSON implementations. */
    const cJSON *a,*b;
    cJSON_ArrayForEach(a,req)for(b=a->next;b;b=b->next)
        if(!strcmp(a->string,b->string))return "BAD_REQUEST";
    if(!bounded_string(req,"request_id",1,64))return "BAD_REQUEST_ID";
    if(!bounded_string(req,"type",1,32))return "BAD_TYPE";
    const char *type=json_string(req,"type");
    if(!strcmp(type,"HELLO"))return bounded_string(req,"name",1,24)?NULL:"BAD_NAME";
    if(!strcmp(type,"REGISTER") || !strcmp(type,"LOGIN")){
        if(!bounded_string(req,"username",1,24) || !bounded_string(req,"password",1,128))return "BAD_FIELDS";
        return "NOT_IMPLEMENTED";
    }
    if(!strcmp(type,"CHALLENGE"))return bounded_string(req,"target",1,24)?NULL:"BAD_TARGET";
    if(!strcmp(type,"MOVE") || !strcmp(type,"RESIGN")){
        const cJSON *rid=cJSON_GetObjectItemCaseSensitive(req,"room_id");
        if(!cJSON_IsNumber(rid) || rid->valuedouble<1 || rid->valuedouble>2147483647 || rid->valuedouble!=rid->valueint)return "BAD_ROOM";
        if(!strcmp(type,"MOVE")){
            const char *uci=json_string(req,"uci");size_t n=strlen(uci);
            if((n!=4 && n!=5) || uci[0]<'a' || uci[0]>'h' || uci[1]<'1' || uci[1]>'8' ||
               uci[2]<'a' || uci[2]>'h' || uci[3]<'1' || uci[3]>'8' || (n==5 && !strchr("qrbn",uci[4])))return "BAD_FIELDS";
        }
        return NULL;
    }
    if(!strcmp(type,"LIST") || !strcmp(type,"PING") || !strcmp(type,"ACCEPT") || !strcmp(type,"DECLINE"))return NULL;
    return "UNKNOWN_COMMAND";
}
