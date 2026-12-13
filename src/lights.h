/* The Brick's coloured lights. */
#ifndef LIGHTS_H
#define LIGHTS_H
/* Call often. dark: the screen is off, so the lights are too. level: 0..1 makes them follow the
   music; below 0 leaves them as Knulli set them. */
void lights_update(int dark, float level);
#endif
