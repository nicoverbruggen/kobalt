#pragma once

// InkView calls used by the desktop PocketBook tests.
#define EVT_KEYPRESS 25
#define EVT_KEYRELEASE 26
#define EVT_KEYREPEAT 28
#define EVT_KEYPRESS_EXT 40
#define EVT_KEYRELEASE_EXT 41
#define EVT_KEYREPEAT_EXT 42

#define IV_KEY_OK 0x0a
#define IV_KEY_UP 0x11
#define IV_KEY_DOWN 0x12
#define IV_KEY_LEFT 0x13
#define IV_KEY_RIGHT 0x14
#define IV_KEY_MINUS 0x15
#define IV_KEY_PLUS 0x16
#define IV_KEY_MENU 0x17
#define IV_KEY_PREV 0x18
#define IV_KEY_NEXT 0x19
#define IV_KEY_BACK 0x1b
#define IV_KEY_PREV2 0x1c
#define IV_KEY_NEXT2 0x1d

enum NET_STATE { NET_STATE_UNKNOWN = -1, DISCONNECTED, CONNECTING, CONNECTED };

enum bt_state {
    BT_STATE_OFF,
    BT_STATE_SUSPENDED,
    BT_STATE_READY,
    BT_STATE_CONNECTED,
    BT_STATE_TRANSFERRING,
    BT_STATE_ERROR
};

constexpr int NET_OK = 0;
constexpr int NET_CONNECTED = 0x0f00;
constexpr int NET_WIFIREADY = 0x0200;
#define SYSTEMSCANNER "/ebrmain/bin/scanner.app"
constexpr int REQ_OPENBOOK = 84;
int FindTaskByAppName(const char *);
int SendRequestToNoWait(int, int, void *, int, int);
int QueryNetwork();
int GetNetSignalQuality();
NET_STATE GetNetState();
int NetConnectAsync(int (*callback)(int));
int NetDisconnectAsync(int (*callback)(int));
int NetMgrStatus();
bool IsFlightModeEnabled();
int GetLastNetConnectionError();
int NetConnectSilent(const char *);

int GetFrontlightState();
int GetFrontlightEnabled();
int GetFrontlightColor();
void SetFrontlightEnabled(int enabled);
void SetFrontlightStateEx(int level, int temporary);
void SetFrontlightColor(int warmth);

int QueryGSensor();
int GetGSensorOrientation();
int GetOrientation();
void SetOrientation(int angle);
