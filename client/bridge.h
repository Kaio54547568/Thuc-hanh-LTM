/* Minimal worker context for Python desktop, without a GTK dependency. */
#ifndef CHESS_BRIDGE_H
#define CHESS_BRIDGE_H
#include <glib.h>
#include "protocol.h"
typedef struct { GAsyncQueue *incoming, *outgoing; gint stop; } BridgeApp;
extern BridgeApp app;
typedef struct {
    char host[64], name[25], password[129], session_token[65];
    unsigned short port;
    int auth_mode;
} Connection;
#endif
