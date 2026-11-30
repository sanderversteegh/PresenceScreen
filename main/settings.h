#pragma once

#include <string>

struct Settings
{
    std::string wifi_ssid;
    std::string wifi_password;
    std::string calendar_url;

    // Scherm uit tussen deze tijden (minuten na middernacht, lokale tijd).
    // Mag over middernacht heen lopen. Gelijke tijden = scherm altijd aan.
    int screen_off_min = 19 * 60;
    int screen_on_min = 7 * 60;
};

// true als het scherm op dit moment (minuten na middernacht) uit moet staan
bool settings_screen_off_at(const Settings &s, int minute_of_day);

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
