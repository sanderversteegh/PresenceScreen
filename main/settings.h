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

    // Persoonlijke pagina (alles optioneel; leeg = niet tonen)
    std::string work_loc;    // kantoor "lat,lon": Buienradar en begin van de route
    std::string home_loc;    // thuis "lat,lon": einde van de route
    std::string maps_key;    // Google Maps API-sleutel (Routes API, reistijd)
    std::string imap_host;
    int imap_port = 993;
    std::string imap_user;
    std::string imap_pass;
    std::string nc_url;      // Nextcloud, bijv. https://cloud.example.nl
    std::string nc_user;
    std::string nc_pass;     // app-wachtwoord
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

// Starttijd van de werkdag (eerste aanraking): datum als JJJJMMDD en minuten na middernacht.
// Geeft false terug als er niets is opgeslagen.
bool workday_load(int &date, int &start_min);
void workday_save(int date, int start_min);
