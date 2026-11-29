#pragma once

#include <string>

struct Settings
{
    std::string wifi_ssid;
    std::string wifi_password;
    std::string calendar_url;
};

// Laadt de instellingen.
// - Is de firmware gebouwd met een ingevulde secrets.h (lokale build), dan worden
//   die waarden gebruikt én opgeslagen in NVS.
// - Is de firmware gebouwd zonder secrets.h (GitHub/OTA build), dan worden de
//   eerder opgeslagen waarden uit NVS gelezen.
// Geeft false terug als er nergens instellingen zijn.
bool settings_load(Settings &out);
