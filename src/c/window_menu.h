#pragma once
#include <pebble.h>

void menu_window_create(void);
void menu_window_destroy(void);
Window *menu_window_get(void);

// Called from main.c when AppMessage delivers readings from the phone.
void menu_window_readings_received(const char *title, const char *text);
