#pragma once

// GT911 touchcontroller (I2C). Alleen "wordt het scherm aangeraakt?", geen coördinaten.

// Zoekt de GT911 op de I2C-bus. Geeft false terug als die niet gevonden is.
bool touch_init();

// true zolang het scherm aangeraakt wordt (false als touch_init mislukt is)
bool touch_pressed();
