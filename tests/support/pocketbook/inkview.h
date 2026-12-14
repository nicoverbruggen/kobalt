#pragma once

// InkView calls used by the desktop PocketBook tests.
enum NET_STATE { NET_STATE_UNKNOWN = -1, DISCONNECTED, CONNECTING, CONNECTED };

constexpr int NET_OK = 0;
constexpr int NET_CONNECTED = 0x0f00;
int QueryNetwork();
NET_STATE GetNetState();
int NetConnectAsync(int (*callback)(int));
int NetDisconnectAsync(int (*callback)(int));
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
