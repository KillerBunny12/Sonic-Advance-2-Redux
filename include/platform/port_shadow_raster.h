#ifndef GUARD_PLATFORM_PORT_SHADOW_RASTER_H
#define GUARD_PLATFORM_PORT_SHADOW_RASTER_H

// SHADOW's body is drawn by the software renderer as one more object of the OBJ layer (so the game's layers cover it like any other sprite).
// port_options.c fills this in before the frame is rendered; gpsp_renderer.cc reads it.
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int want;   // set by port_options.c: there is a body to draw this frame
    int ready;  // set by the renderer: the palette entries were found, the body is drawn in the OBJ layer
    int prio;   // OBJ priority (0 = front)
    int dstW, dstH;       // frame box
    int pivX, pivY;       // pivot inside the box
    int posX, posY;       // pivot on the screen
    float cosA, sinA;     // rotation
    int flip;             // mirrored horizontally
    int srcX, srcY;       // frame position in the atlas
    int atlasW;
    const unsigned char *atlas;
    int numColors;                 // palette entries used (index 0 = transparent)
    unsigned short rgb555[64];     // colour per atlas index
    unsigned char entry[64];       // OBJ palette entry chosen for each atlas index (filled by the renderer)
} PortShadowRaster;

extern PortShadowRaster gPortShRaster;

#ifdef __cplusplus
}
#endif

#endif
