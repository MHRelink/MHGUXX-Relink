#define RELINK_FILTER_OPAQUE 1
vec4 relink_filter(ivec2 p) { return texelFetch(inputImage, p*2, 0); }
