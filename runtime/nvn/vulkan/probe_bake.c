// CPU-only probe baker, shared with the offline regression runner.
// Static stage MOD triangle strips -> temporary fine occupancy -> hemispherical
// integration. The persistent result is illumination, not a surface mesh.
#include "probe_bake.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#endif

enum { X = 2*LR_WIDTH, Y = 2*LR_HEIGHT, Z = X, MAX_ARCHIVE = 192<<20, MAX_RAW = 24<<20 };
enum { MOD = 0x58a15856, MRL = 0x2749c8a8, TEX = 0x241f5deb };
typedef struct { float v[3]; } V;
typedef struct { uint8_t rgb[3], opacity; } Voxel;
typedef struct { V color; float opacity; } Surface;
typedef struct { const uint8_t *p; size_t n; } Bytes;
typedef struct {
    Bytes arc, mod, mrl;
    unsigned count;
    Surface *materials;
    Voxel *grid;
    LrVolume *out;
    unsigned triangles, pixels;
    LrCancel cancel;
    void *ctx;
} World;

static uint16_t u16(const uint8_t *p) { uint16_t n; memcpy(&n,p,2); return n; }
static uint32_t u32(const uint8_t *p) { uint32_t n; memcpy(&n,p,4); return n; }
static V point(const uint8_t *p) { V v; memcpy(&v,p,12); return v; }
static float clampf(float x, float lo, float hi) { return fminf(hi,fmaxf(lo,x)); }
static uint8_t quant(float x) { return (uint8_t)(clampf(x,0,1)*255.f+0.5f); }
static bool fits(Bytes b, uint32_t off, uint64_t n) { return off <= b.n && n <= b.n-off; }
static bool valid(V v) {
    for (int k=0;k<3;k++) if (!(fabsf(v.v[k]) < 500000.f)) return false;
    return true;
}

bool lr_area_path(const LrArea *a, char path[128]) {
    if (a->area > 99 || a->night > 1) return false;
    if (a->kind == 1 && a->map && a->map <= 99)
        snprintf(path,128,"nativeNX/arc/stage/m%02u%c/a%02u.arc",a->map,a->night?'n':'d',a->area);
    else if (a->kind == 2 && a->map <= 7 && !a->night)
        snprintf(path,128,"nativeNX/arc/village/v%02u/a%02u.arc",a->map,a->area);
    else return false;
    return true;
}

static Bytes read_arc(const char *path) {
    FILE *f = fopen(path,"rb");
    if (!f) return (Bytes){0};
    long n = fseek(f,0,SEEK_END) ? -1 : ftell(f);
    rewind(f);
    uint8_t *p = n >= 12 && n <= MAX_ARCHIVE ? malloc(n) : NULL;
    if (p && (fread(p,1,n,f)!=(size_t)n || memcmp(p,"ARC\0",4) || u16(p+4)!=17 ||
              u16(p+6)>4096 || 12+80*u16(p+6)>n)) { free(p); p=NULL; }
    fclose(f);
    return (Bytes){p,p ? (size_t)n : 0};
}

static Bytes resource(World *w, const char *name, unsigned type) {
    for (unsigned i=0;i<u16(w->arc.p+6);++i) {
        const uint8_t *e=w->arc.p+12+80*i;
        if (u32(e+64)!=type || strncmp((const char *)e,name,64)) continue;
        unsigned bytes=u32(e+68), off=u32(e+76);
        uLongf n=u32(e+72)&0x1fffffff;
        if (!bytes || !n || n>MAX_RAW || !fits(w->arc,off,bytes)) break;
        uint8_t *dst=malloc(n);
        if (!dst) break;
        if (n==bytes) memcpy(dst,w->arc.p+off,n);
        else if (uncompress(dst,&n,w->arc.p+off,bytes)!=Z_OK || n!=(u32(e+72)&0x1fffffff)) {
            free(dst); break;
        }
        return (Bytes){dst,n};
    }
    return (Bytes){0};
}

// Use the game's coarsest BC mip for the diffuse colour. A neutral material is
// safer than guessing a swizzle when an override has a different TEX layout.
static V albedo(Bytes b) {
    V neutral={{0.47f,0.47f,0.47f}};
    if (b.n<28 || memcmp(b.p,"TEX\0",4)) return neutral;
    unsigned mips=b.p[8]&63, fmt=b.p[13];
    if (mips<3 || mips>16 || !fits(b,20,mips*4) || (fmt!=0x13 && fmt!=0x17 && fmt!=0x15)) return neutral;
    uint64_t addr=20+4*mips+(uint64_t)u32(b.p+20+4*(mips-1))+(fmt==0x13 ? 0 : 8);
    if (addr+8>b.n) return neutral;
    const uint8_t *bc=b.p+addr;
    unsigned a=u16(bc), c=u16(bc+2), sel=bc[4]&3;
    float f=sel==0 ? 0 : sel==1 ? 1 : (a<=c && fmt==0x13) ? 0.5f : (sel-1)/3.f;
    V mean;
    for (int k=0;k<3;k++) {
        unsigned sh=k==0?11:k==1?5:0, mask=k==1?63:31;
        mean.v[k]=(((a>>sh)&mask)*(1-f)+((c>>sh)&mask)*f)/mask;
    }
    return mean;
}

static bool materials(World *w) {
    Bytes m=w->mod,b=w->mrl;
    if (m.n<112 || memcmp(m.p,"MOD\0",4) || u16(m.p+4)!=212 || u16(m.p+6)) return false;
    w->count=u16(m.p+10);
    uint32_t names=u32(m.p+44);
    if (!w->count || w->count>1024 || !fits(m,names,128*w->count)) return false;
    w->materials=calloc(w->count,sizeof(Surface));
    if (!w->materials) return false;
    bool have=b.n>=28 && !memcmp(b.p,"MRL\0",4) && u32(b.p+8)<=1024 && u32(b.p+12)<=1024 &&
              fits(b,u32(b.p+24),60*u32(b.p+8)) && fits(b,28,76*u32(b.p+12));
    V colors[1024]={0};
    bool decoded[1024]={0};
    for (unsigned i=0;i<w->count;i++) {
        if (w->cancel(w->ctx)) return false;
        Surface *s=&w->materials[i];
        *s=(Surface){.color={{0.47f,0.47f,0.47f}},.opacity=1};
        if (!have) continue;
        const uint8_t *name=m.p+names+128*i;
        uint32_t id=(uint32_t)crc32(0,name,strnlen((const char*)name,128))^0xffffffffu;
        for (unsigned j=0;j<u32(b.p+8);j++) {
            const uint8_t *row=b.p+u32(b.p+24)+60*j;
            if (id!=u32(row+4)) continue;
            unsigned cmd=u32(row+52), bytes=u32(row+8);
            if (!fits(b,cmd,bytes) || bytes>16384) break;
            for (unsigned k=0;k+8<=bytes;k+=4) {
                if (u32(b.p+cmd+k)!=0x371dcdc3) continue;
                unsigned t=u32(b.p+cmd+k+4)-1;
                if (t>=u32(b.p+12)) break;
                char path[65]={0};
                memcpy(path,b.p+40+76*t,64);
                const char *label=strrchr(path,'\\');
                label=label ? label+1 : path;
                if (strstr(label,"enkei") || strstr(label,"sky") || strstr(label,"tenkyu") ||
                    strstr(label,"kage") || strstr(label,"mizu") || strstr(label,"water") ||
                    strstr(label,"far0") || strstr(label,"mist") || strstr(label,"sea0") ||
                    strstr(label,"kumo") || strstr(label,"_IKARI")) { s->opacity=0; break; }
                if (strstr(label,"leaf") || strstr(label,"kusa") || strstr(label,"tuta")) s->opacity=0.33f;
                if (!decoded[t]) {
                    Bytes tex=resource(w,path,TEX);
                    colors[t]=albedo(tex);
                    free((void*)tex.p);
                    decoded[t]=true;
                }
                s->color=colors[t];
                break;
            }
            break;
        }
    }
    return true;
}

// Static meshes use float3 positions, a local strip index base and 0xffff
// restarts. Other layouts, translucent decals and separate moving props stay
// in the real-time path. The grid is anchored to the area, never the camera.
typedef struct {
    const uint8_t *vb, *ib;
    unsigned stride, base, count, indices;
    Surface surface;
} Mesh;
static bool mesh_view(World *w, unsigned index, Mesh *mesh) {
    Bytes b=w->mod;
    const uint8_t *r=b.p+u32(b.p+48)+48*index;
    unsigned material=u16(r+5)>>4, n=u16(r+2), stride=r[10], start=u32(r+12);
    unsigned first=u32(r+24), indices=u32(r+28);
    if (n<3 || material>=w->count || stride<20 || stride>64 || start>65535 || indices<3 || indices>500000) return false;
    uint64_t vb=(uint64_t)u32(b.p+52)+u32(r+16)+(uint64_t)start*stride;
    uint64_t ib=(uint64_t)u32(b.p+56)+first*2ull;
    if (vb+stride*n>b.n || ib+indices*2>b.n) return false;
    Surface surf=w->materials[material];
    if (surf.opacity==0 || (r[9]>=2 && surf.opacity==1)) return false;
    if (r[9]==1) surf.opacity=fminf(surf.opacity,0.43f);
    *mesh=(Mesh){b.p+vb,b.p+ib,stride,start,n,indices,surf};
    return true;
}

static int quantile(const unsigned *bins, unsigned target) {
    unsigned sum=0;
    for (int i=0;i<512;i++) if ((sum+=bins[i])>=target) return i-256;
    return 255;
}
static bool bounds(World *w) {
    unsigned bins[3][512]={0}, total=0, work=0;
    unsigned n=u16(w->mod.p+8);
    if (!n || n>4096 || !fits(w->mod,u32(w->mod.p+48),48*n)) return false;
    for (unsigned i=0;i<n;i++) {
        Mesh mesh;
        if (!mesh_view(w,i,&mesh)) continue;
        if ((work+=mesh.count)>1500000) return false;
        for (unsigned j=0;j<mesh.count;j++) {
            V p=point(mesh.vb+j*mesh.stride);
            if (!valid(p) || fabsf(p.v[0])>12288 || fabsf(p.v[2])>12288 || fabsf(p.v[1])>7168) continue;
            for (int k=0;k<3;k++) bins[k][256+(int)floorf(p.v[k]/128)]++;
            total++;
        }
    }
    if (total<12) return false;
    float center[3], step=128;
    for (int k=0;k<3;k++) {
        int lo=quantile(bins[k],1+total/50);
        int hi=quantile(bins[k],total-total/50)+1;
        center[k]=(hi+lo)*64.f;
        step=fmaxf(step,128.f*(hi-lo)/(k==1 ? LR_HEIGHT-6 : LR_WIDTH-6));
    }
    step=ceilf(step/16)*16;
    for (int k=0;k<3;k++)
        w->out->origin[k]=(roundf(center[k]/step)-(k==1 ? LR_HEIGHT : LR_WIDTH)*0.5f+0.5f)*step;
    w->out->spacing=step;
    return true;
}

static void raster(World *w, V a, V b, V c, Voxel lit) {
    if (!valid(a) || !valid(b) || !valid(c)) return;
    const int dims[3]={X,Y,Z};
    for (int k=0;k<3;k++) {
        float off=w->out->origin[k], inv=2.f/w->out->spacing;
        a.v[k]=(a.v[k]-off)*inv+0.5f;
        b.v[k]=(b.v[k]-off)*inv+0.5f;
        c.v[k]=(c.v[k]-off)*inv+0.5f;
        if (fmaxf(a.v[k],fmaxf(b.v[k],c.v[k]))<-.5f ||
            fminf(a.v[k],fminf(b.v[k],c.v[k]))>dims[k]-.5f) return;
        b.v[k]-=a.v[k]; c.v[k]-=a.v[k];
    }
    // Rasterize along the largest projected area, including vertical walls.
    float best=0,det=0;
    int z=0;
    for (int k=0;k<3;k++) {
        int u=(k+1)%3,v=(k+2)%3;
        float d=b.v[u]*c.v[v]-b.v[v]*c.v[u];
        if (fabsf(d)>best) { best=fabsf(d); det=d; z=k; }
    }
    if (best<0.001f) return;
    int x=(z+1)%3, y=(z+2)%3;
    int lo[3],hi[3],p[3];
    for (int k=0;k<3;k++) {
        lo[k]=(int)fmaxf(0,ceilf(a.v[k]+fminf(0,fminf(b.v[k],c.v[k]))));
        hi[k]=(int)fminf(dims[k]-1,floorf(a.v[k]+fmaxf(0,fmaxf(b.v[k],c.v[k]))));
    }
    if (lo[x]>hi[x] || lo[y]>hi[y]) return;
    w->pixels+=(hi[x]-lo[x]+1)*(hi[y]-lo[y]+1);
    for (p[y]=lo[y];p[y]<=hi[y];p[y]++) for (p[x]=lo[x];p[x]<=hi[x];p[x]++) {
        float dx=p[x]-a.v[x],dy=p[y]-a.v[y];
        float u=(dx*c.v[y]-dy*c.v[x])/det, v=(dy*b.v[x]-dx*b.v[y])/det;
        if (u<0 || v<0 || u+v>1.00001f) continue;
        p[z]=(int)floorf(a.v[z]+u*b.v[z]+v*c.v[z]+.5f);
        if ((unsigned)p[z]>=(unsigned)dims[z]) continue;
        Voxel *dst=&w->grid[(p[1]*Z+p[2])*X+p[0]];
        if (dst->opacity<=lit.opacity) *dst=lit;
    }
    w->triangles++;
}

static bool voxelize(World *w) {
    unsigned work=0;
    for (unsigned i=0;i<u16(w->mod.p+8);i++) {
        if (w->cancel(w->ctx)) return false;
        Mesh m;
        if (!mesh_view(w,i,&m)) continue;
        if ((work+=m.indices)>2400000) return false;
        unsigned a=UINT32_MAX,b=UINT32_MAX;
        for (unsigned j=0;j<m.indices;j++) {
            unsigned token=u16(m.ib+2*j);
            unsigned c=token==65535 ? UINT32_MAX : token-m.base;
            if (a<m.count && b<m.count && c<m.count && a!=b && b!=c && a!=c) {
                const uint8_t *p=m.vb+a*m.stride,*q=m.vb+b*m.stride,*r=m.vb+c*m.stride;
                Voxel lit={.opacity=quant(m.surface.opacity)};
                for (int k=0;k<3;k++) {
                    int off=m.stride-4+k;
                    float painted=(p[off]+q[off]+r[off])/381.f;
                    lit.rgb[k]=quant(m.surface.color.v[k]*(0.22f+0.78f*clampf(painted,0,1.15f)));
                }
                raster(w,point(p),point(q),point(r),lit);
                if (w->pixels>48000000) return false;
            }
            a=b; b=c;
        }
    }
    return w->triangles>0;
}

enum { SKY=24, RAYS=40, STEPS=32 };
typedef struct { V dir; int8_t dx[STEPS],dy[STEPS],dz[STEPS]; } Ray;

static void directions(Ray rays[RAYS]) {
    for (int i=0;i<RAYS;i++) {
        float y=i<SKY ? (i+0.5f)/SKY : -(i-SKY+0.5f)/(RAYS-SKY);
        float r=sqrtf(1-y*y), a=i*2.39996323f;
        Ray *ray=&rays[i];
        ray->dir=(V){{r*cosf(a),y,r*sinf(a)}};
        for (int j=0;j<STEPS;j++) {
            float t=1.35f+j*0.94f;
            ray->dx[j]=(int8_t)floorf(1+t*ray->dir.v[0]);
            ray->dy[j]=(int8_t)floorf(1+t*y);
            ray->dz[j]=(int8_t)floorf(1+t*ray->dir.v[2]);
        }
    }
}

static void integrate(World *w, const Ray rays[RAYS], int x,int y,int z) {
    float blocked=0, moment[3]={0}, irradiance[3]={0};
    for (int i=0;i<RAYS;i++) {
        const Ray *ray=&rays[i];
        float through=1.f;
        int last=-1;
        for (int j=0;j<STEPS;j++) {
            int a=2*x+ray->dx[j], b=2*y+ray->dy[j], c=2*z+ray->dz[j];
            if ((unsigned)a>=X || (unsigned)b>=Y || (unsigned)c>=Z) break;
            int loc=(b*Z+c)*X+a;
            if (last==loc) continue;
            last=loc;
            Voxel surface=w->grid[loc];
            if (!surface.opacity) continue;
            float loss=through*(surface.opacity/255.f);
            float falloff=1.f/(1.f+j*j*0.0075f);
            if (i<SKY) {
                float f=loss*(0.45f+0.55f*falloff)*(0.5f+ray->dir.v[1])/SKY;
                blocked+=f;
                for (int k=0;k<3;k++) moment[k]+=f*ray->dir.v[k];
            }
            for (int k=0;k<3;k++) {
                float reflected=surface.rgb[k]/255.f;
                irradiance[k]+=loss*falloff*reflected*reflected;
            }
            through-=loss;
            if (through<0.05f) break;
        }
    }
    uint8_t *light=w->out->field[0][y][z][x];
    uint8_t *dir=w->out->field[1][y][z][x];
    for (int k=0;k<3;k++) {
        light[k]=quant(sqrtf(irradiance[k]/RAYS));
        dir[k]=quant(0.5f+0.5f*moment[k]);
    }
    light[3]=quant(1-blocked);
    dir[3]=255;
}

static bool solve(World *w, const LrArea *area, LrPreview preview) {
    Ray rays[RAYS];
    directions(rays);
    int center[3];
    for (int i=0;i<3;i++) {
        float pos=(area->eye[i]-w->out->origin[i])/w->out->spacing;
        center[i]=(int)clampf(roundf(pos),0,i==1 ? LR_HEIGHT-1 : LR_WIDTH-1);
    }
    for (int pass=0;pass<2;pass++) {
        for (int y=0;y<LR_HEIGHT;y++) for (int z=0;z<LR_WIDTH;z++) {
            if (w->cancel(w->ctx)) return false;
            for (int x=0;x<LR_WIDTH;x++) {
                bool near_eye=abs(x-center[0])<=12 && abs(z-center[2])<=12 && abs(y-center[1])<=6;
                if (near_eye==(pass==0)) integrate(w,rays,x,y,z);
            }
        }
        if (!pass && preview) preview(w->ctx,w->out);
    }
    return true;
}

// Bounded cache records. Check both the entire mounted ARC and decompressed
// probe data. A partial write cannot replace the previous complete bake.
typedef struct { uint32_t magic, version, key, source, length, checksum; } Header;

static bool load_cache(const char *path, uint32_t key, uint32_t source, LrVolume *out) {
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    Header h;
    bool ok=fread(&h,1,sizeof h,f)==sizeof h && h.magic==0x5042524c && h.version==LR_CACHE_VERSION &&
            h.key==key && h.source==source && h.length>0 && h.length<=compressBound(sizeof *out);
    uint8_t *buf=ok ? malloc(h.length) : NULL;
    uLongf n=sizeof *out;
    ok=buf && fread(buf,1,h.length,f)==h.length && fgetc(f)==EOF &&
       uncompress((uint8_t*)out,&n,buf,h.length)==Z_OK && n==sizeof *out &&
       crc32(0,(uint8_t*)out,n)==h.checksum && out->spacing>=128 && out->spacing<=2048 &&
       valid(point((uint8_t*)out->origin));
    free(buf); fclose(f);
    return ok;
}

static bool store_cache(const char *dir, const char *path, uint32_t key, uint32_t source, LrVolume *out) {
    uLongf n=compressBound(sizeof *out);
    uint8_t *buf=malloc(n);
    if (!buf || compress2(buf,&n,(uint8_t*)out,sizeof *out,1)!=Z_OK) { free(buf); return false; }
    Header header={0x5042524c,LR_CACHE_VERSION,key,source,(uint32_t)n,(uint32_t)crc32(0,(uint8_t*)out,sizeof *out)};
    char temp[1200];
    snprintf(temp,sizeof temp,"%s.%lu.tmp",path,(unsigned long)getpid());
#ifdef _WIN32
    _mkdir(dir);
#else
    mkdir(dir,0755);
#endif
    FILE *f=fopen(temp,"wb");
    bool ok=f && fwrite(&header,1,sizeof header,f)==sizeof header && fwrite(buf,1,n,f)==n;
    free(buf);
    if (f && fclose(f)) ok=false;
    if (ok) {
#ifdef _WIN32
        ok=MoveFileExA(temp,path,MOVEFILE_REPLACE_EXISTING)!=0;
#else
        ok=rename(temp,path)==0;
#endif
    }
    if (!ok && f) remove(temp);
    return ok;
}

int lr_bake(const LrArea *a, const char *source, const char *cache, LrVolume *out,
            LrCancel cancel, LrPreview preview, void *ctx) {
    char check[128], name[64], path[1100];
    if (!lr_area_path(a,check) || !source || !out || !cancel || !cache || strlen(cache)>1024) return LR_NO_MAP;
    if (a->kind==1) snprintf(name,sizeof name,"stage\\m%02u%c\\m%02ua%02u%c\\m%02ua%02u%c",
        a->map,a->night?'n':'d',a->map,a->area,a->night?'n':'d',a->map,a->area,a->night?'n':'d');
    else snprintf(name,sizeof name,"stage\\v%02u\\v%02ua%02u\\v%02ua%02u",a->map,a->map,a->area,a->map,a->area);
    snprintf(path,sizeof path,"%s/%c%02u%c-a%02u.lrp",cache,a->kind==1?'m':'v',a->map,a->night?'n':'d',a->area);
    World w={.arc=read_arc(source),.out=out,.ctx=ctx,.cancel=cancel};
    if (!w.arc.p) return LR_NO_MAP;
    int result=LR_FAILED;
    uint32_t stage=a->kind<<24 | a->night<<16 | a->map<<8 | a->area;
    uint32_t fingerprint=(uint32_t)crc32(0,w.arc.p,(uInt)w.arc.n);
    if (cancel(ctx)) goto done;
    if (!a->refresh && load_cache(path,stage,fingerprint,out)) { result=LR_HIT; goto done; }
    memset(out,0,sizeof *out);
    w.mod=resource(&w,name,MOD);
    if (!w.mod.p) { result=LR_NO_MAP; goto done; }
    w.mrl=resource(&w,name,MRL);
    if (!materials(&w) || !bounds(&w)) goto done;
    free((void*)w.arc.p); w.arc.p=NULL;
    w.grid=calloc(X*Y*Z,sizeof *w.grid);
    if (!w.grid || !voxelize(&w) || !solve(&w,a,preview) || cancel(ctx)) goto done;
    result=store_cache(cache,path,stage,fingerprint,out) ? LR_BAKED : LR_VOLATILE;
done:
    free(w.grid); free(w.materials);
    free((void*)w.arc.p); free((void*)w.mod.p); free((void*)w.mrl.p);
    return cancel(ctx) ? LR_CANCELLED : result;
}
