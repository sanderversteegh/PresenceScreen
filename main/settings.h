#pragma once

#include <string>

struct Settings
{
    std::string wifi_ssid;
    std::string wifi_password;
    std::string calendar_url;
};

// Laadt de instellingen uit NVS.
// - Is de firmware gebouwd met een ingevulde secrets.h (lokale build), dan worden
//   die waarden eenmalig in NVS gezet: alleen als secrets.h anders is dan bij de
//   vorige keer. Zo blijven wijzigingen via het instelportaal behouden.
// - Is de firmware gebouwd zonder secrets.h (GitHub/OTA build), dan worden alleen
//   de waarden uit NVS gebruikt.
// Geeft false terug als WiFi of agenda-URL ontbreekt (velden die er zijn, zijn ingevuld).
bool settings_load(Settings &out);

// Slaat de instellingen op in NVS (bijv. vanuit het instelportaal).
bool settings_save(const Settings &s);
