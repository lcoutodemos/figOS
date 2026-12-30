// figOS on the Waveshare ESP32-S3-Touch-AMOLED-1.75C and the Elecrow CrowPanel 1.28 with its reference apps (apps/: Timer, Lamp
// and Orbit (the CrowPanel's), Pomodoro, 2048, Level, Weather, Tilt Maze, Controller, Notes, and Sample UI, every component
// in use: 11 of the 32 an OS holds, built-in and installed).
// A product built on figOS has a main of its own that registers its apps as well.
#include "figos.h"
#include "tiltmaze.h"
#include "controller.h"
#include "notes.h"
#include "weather.h"
#include "level.h"
#include "tiles.h"
#include "pomodoro.h"
#include "timer.h"
#include "playground.h"
#include "lamp.h"
#include "orbit.h"
#include "meet.h"

void app_main(void)
{
    fig_app_register(&TIMER_APP);
    fig_app_register(&LAMP_APP);          // (only on a board with LEDs: its .needs)
    fig_app_register(&ORBIT_APP);
    fig_app_register(&POMODORO_APP);
    fig_app_register(&TILES_APP);
    fig_app_register(&LEVEL_APP);
    fig_app_register(&WEATHER_APP);
    fig_app_register(&TILTMAZE_APP);
    fig_app_register(&CONTROLLER_APP);
    fig_app_register(&NOTES_APP);
    fig_app_register(&PLAYGROUND_APP);
    fig_app_register(&MEET_APP);
    fig_run();
}
