// Dihedra: uniforms shared by Swift (through the bridging header) and Metal.
// Plain floats only, so the layout is identical in C, Swift and MSL.
#ifndef DH_SHADER_TYPES_H
#define DH_SHADER_TYPES_H

typedef struct {
  float resolutionX;  // drawable size in pixels
  float resolutionY;
  float time;         // seconds since launch
  float k;            // smoothed symmetry; seamless when it is a whole number
  float fine;         // offset inside the current detent, -1..1
  float energy;       // reserved for the phase 4 FFT bands
  float sourceMix;    // camera pipeline only: 0 shows the glass, 1 the camera
  float sourceAngle;  // camera pipeline only: clockwise turn, in radians, that levels the camera image
  float foldK;        // the mirrors' k: k, pulled below a whole number by rough feedback to open the seam
  float wakeX;        // the fastest stroke's finger on screen, in the shader's units
  float wakeY;
  float wakeVX;       // and the stroke's motion, folded into the mirrors' first wedge, per second
  float wakeVY;
  float lookGlass;    // how much of each instrument's look; they sum to about 1
  float lookBells;
  float lookStrings;
} DHUniforms;

// Notes that can ring at once: the core's kVoices.
#define DH_VOICE_LIGHTS 6

// One voice's light, in buffer(1), an array of DH_VOICE_LIGHTS.
typedef struct {
  float ringX;       // where the strike landed, on screen
  float ringY;
  float ringRadius;  // how far its ring has spread
  float ringLight;   // 1 at the strike, 0 once it has faded
  float glowX;       // the finger, on screen
  float glowY;
  float glowLight;   // 0 once a lifted finger's glow has faded
  float hue;         // the note, from 0 at the center to 1 at the edge
} DHVoiceLight;

#endif
