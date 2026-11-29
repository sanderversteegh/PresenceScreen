#pragma once

// Callback om voortgang/status op het scherm te tonen
typedef void (*ota_status_cb_t)(const char *text, bool error);

// Versie van de draaiende firmware (bijv. "v1.2.0" of "0.0.0-local")
const char *ota_current_version();

// True als deze firmware net via OTA is geïnstalleerd en nog bevestigd moet worden
bool ota_pending_verify();

// Bevestigt dat de nieuwe firmware goed werkt (annuleert de automatische rollback)
void ota_mark_valid();

// Terug naar de vorige firmware en herstarten
void ota_rollback();

// Kijkt op GitHub (releases/latest) of er een nieuwere versie is en installeert
// die. Bij een geslaagde update herstart het apparaat en keert deze functie niet terug.
void ota_check_and_update(const char *github_repo, ota_status_cb_t status);
