#pragma once

#include <string>

// Gegevens voor de persoonlijke pagina. Elke functie doet één (HTTPS/TLS) verzoek
// en blokkeert tot het antwoord binnen is of de time-out verstrijkt.

struct RainInfo
{
    bool ok = false;
    std::string error;
    int count = 0;           // aantal metingen (normaal 24 = 2 uur per 5 minuten)
    float mm[24] = {};       // neerslag in mm/u
    char time[24][8] = {};   // "HH:MM"
};

// Buienradar: neerslag voor de komende 2 uur op `location` ("lat,lon")
RainInfo rain_fetch(const std::string &location);

// Korte samenvatting, bijv. "Droog tot 13:05" of "Lichte regen vanaf 12:20"
std::string rain_summary(const RainInfo &r);

struct CountInfo
{
    bool ok = false;
    std::string error;
    int count = 0;      // ongelezen berichten
    int groups = 0;     // Talk: aantal gesprekken met ongelezen berichten
};

// IMAP over TLS (poort 993): aantal ongelezen berichten in INBOX
CountInfo mail_unread(const std::string &host, int port, const std::string &user, const std::string &pass);

// Nextcloud Mail: ongelezen berichten in de inbox van alle mailaccounts in Nextcloud
CountInfo nc_mail_unread(const std::string &base_url, const std::string &user, const std::string &app_pass);

// Nextcloud Talk: ongelezen berichten over alle gesprekken
CountInfo talk_unread(const std::string &base_url, const std::string &user, const std::string &app_pass);

struct RouteInfo
{
    bool ok = false;
    std::string error;
    int minutes = 0;        // reistijd inclusief vertraging
    int delay_minutes = 0;  // vertraging door files
};

// Google Routes API: reistijd met de auto van `from` naar `to` ("lat,lon") met actuele files
RouteInfo route_fetch(const std::string &from, const std::string &to, const std::string &api_key);

// true als `s` de vorm "lat,lon" heeft (bijv. "52.0907,5.1214")
bool location_valid(const std::string &s);
