// Getting a board onto the network and configured without a compiler:
//  - Improv Serial: the web flasher (ESP Web Tools) asks for Wi-Fi right after flashing.
//  - Setup network: "HomeBot-Setup-XXXX" (WPA2, password shown on screen with a QR code) and a
//    captive settings page at http://192.168.4.1. Opens by itself on a board with no Wi-Fi (or one
//    that hasn't connected for 2 minutes since boot), or when the BOOT key is held for 5 s.
//  - Settings page on the LAN (http://homebot-bot.local): open on a fresh board; once secrets are set
//    it needs the admin password (HTTP basic auth, user "admin") or the setup window above.
//    Secret fields are write-only: the page never sends a saved key, token or password back.
//  - Firmware update: upload on the settings page, or ArduinoOTA with the admin password.
//  - Serial commands (115200): "imu on|off" (imu_stream.h), "setup", "reboot".
#pragma once

void provision_begin();          // after settings_begin(): starts the serial + web task
bool provision_ap_active();      // the setup network is up (Wi-Fi code must keep AP+STA mode)
void provision_on_wifi();        // the station just connected
void provision_request_setup();  // BOOT held 5 s: setup network + open page for 10 minutes
bool provision_mdns();           // start mDNS ("homebot-bot") once; true while it runs
