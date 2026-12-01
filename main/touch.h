#pragma once

// GT911 touchcontroller (I2C)

// Zoekt de GT911 op de I2C-bus. Geeft false terug als die niet gevonden is.
bool touch_init();

// true zolang het scherm aangeraakt wordt (false als touch_init mislukt is).
// x/y (mag nullptr zijn) krijgen de laatst gemeten positie in schermpixels.
bool touch_read(int *x = nullptr, int *y = nullptr);
