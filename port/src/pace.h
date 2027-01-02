/* pace.c: a picture for every tick of the game, each on the screen for two refreshes. */
#ifndef H2_PACE_H
#define H2_PACE_H
extern struct h2_panel { unsigned short width, height; } h2_panel;      /* the screen's size, as the driver's window wants it (fbdev_window); h2_pace_screens asks for it */
struct h2_rect { int x, y, w, h; };
struct h2_rect h2_on_panel(int width, int height);     /* where the picture is on a screen of that size: four to three, as large as it fits; y from the top */
long long h2_refresh_near(long long ns);   /* the time of the panel's refresh nearest to that time (CLOCK_MONOTONIC, ns); 0 while it is not known */
void h2_pace_game(void);                   /* the game's thread, once a picture is recorded and before it begins the next */
void h2_pace_blank(void);                  /* the refresh thread, once the game has counted a refresh */
int h2_pace_screens(int want);              /* the graphics thread, before it opens the display: room for that many pictures in the screen's memory; 0 puts the old size back */
void h2_pace_window(void);                 /* the driver's thread, before the window is drawn into: until its buffer has left the screen */
void h2_pace_swapped(void);                /* the driver's thread: a picture was handed over to be shown */
void h2_pace_settle(void);                 /* until every picture asked for is seen, before the display is closed */
void h2_pace_unshown(void);                /* the graphics thread: a picture that the driver will not show */
#endif
