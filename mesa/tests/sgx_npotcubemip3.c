/*
 * Copyright © 2026 servidorjarvis1-svg
 * SPDX-License-Identifier: MIT
 */

/*
 * Mipmapped NPOT cube maps sampled one 2D face at a time (sgx_program.c
 * lower_npot_cube + npot_levels): every face, every level, NEAREST and the
 * LINEAR_MIPMAP_* filters, sides 3, 5, 7, 9, 15 and 17.  All levels are
 * uploaded by hand with a known colour per face/level/texel, so the CPU
 * reference is exact (no glGenerateMipmap).  A shader bias picks the level:
 * the centre of a face-sized quad is a texel centre at LOD 0, so bias l asks
 * for level l; bias l + 0.5 asks for the blend of l and l + 1.
 *
 *   sgx_npotcubemip [N]
 *
 * zig cc -target x86-linux-gnu.2.36 -O2 -isystem <root>/usr/include -o \
 *   sgx_npotcubemip sgx_npotcubemip.c <root>/usr/lib/i386-linux-gnu/libEGL.so.1 \
 *   <root>/usr/lib/i386-linux-gnu/libGLESv2.so.2 -lm
 */
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 32
#define ES3_BIT 0x00000040

static int N = 15;
static int levels;

static int
side(int l)
{
   int s = N >> l;
   return s < 1 ? 1 : s;
}

/* a level's texel names its face, level, column and row */
static void
texel(int f, int l, int i, int j, unsigned char *px)
{
   int s = side(l);

   px[0] = (unsigned char)(s > 1 ? i * 250 / (s - 1) : 0);
   px[1] = (unsigned char)(s > 1 ? j * 250 / (s - 1) : 0);
   px[2] = (unsigned char)(20 + f * 32 + l * 8);
   px[3] = 255;
}

static GLuint
prog(void)
{
   GLuint p = glCreateProgram();
   const char *vs = "#version 300 es\n"
                    "layout(location=0) in vec2 a; layout(location=1) in vec3 d;"
                    " out vec3 vd;\n"
                    "void main(){ vd = d; gl_Position = vec4(a, 0.0, 1.0); }\n";
   const char *fs = "#version 300 es\n"
                    "precision highp float; uniform samplerCube s; uniform float bias;"
                    " in vec3 vd; layout(location=0) out vec4 frag;\n"
                    "void main(){ frag = textureLod(s, vd, bias); }\n";
   const char *src[2] = {vs, fs};
   GLenum ty[2] = {GL_VERTEX_SHADER, GL_FRAGMENT_SHADER};

   for (int i = 0; i < 2; i++) {
      GLuint sh = glCreateShader(ty[i]);
      GLint ok;

      glShaderSource(sh, 1, &src[i], NULL);
      glCompileShader(sh);
      glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
      if (!ok) {
         char log[1024];

         glGetShaderInfoLog(sh, sizeof log, NULL, log);
         printf("compile: %s\n", log);
         exit(1);
      }
      glAttachShader(p, sh);
   }
   glBindAttribLocation(p, 0, "a");
   glBindAttribLocation(p, 1, "d");
   glLinkProgram(p);
   return p;
}

static const float axis[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                 {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
static const float sx[6][3] = {{0, 0, -1}, {0, 0, 1}, {1, 0, 0},
                               {1, 0, 0},  {1, 0, 0}, {-1, 0, 0}};
static const float sy[6][3] = {{0, -1, 0}, {0, -1, 0}, {0, 0, 1},
                               {0, 0, -1}, {0, -1, 0}, {0, -1, 0}};

/* one face's quad; the centre pixel reads the face's centre direction */
static void
draw_face(int f, GLuint p, float bias)
{
   static const float pos[] = {-1, -1, 1, -1, -1, 1, -1, 1, 1, -1, 1, 1};
   float dv[6][3];

   for (int k = 0; k < 3; k++) {
      dv[0][k] = axis[f][k] - sx[f][k] - sy[f][k];
      dv[1][k] = axis[f][k] + sx[f][k] - sy[f][k];
      dv[2][k] = axis[f][k] - sx[f][k] + sy[f][k];
      dv[3][k] = dv[2][k];
      dv[4][k] = dv[1][k];
      dv[5][k] = axis[f][k] + sx[f][k] + sy[f][k];
   }
   glUniform1f(glGetUniformLocation(p, "bias"), bias);
   glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
   glEnableVertexAttribArray(0);
   glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 0, dv);
   glEnableVertexAttribArray(1);
   glViewport(0, 0, W, W);
   glClearColor(0.25f, 0.25f, 0.25f, 1.0f);
   glClear(GL_COLOR_BUFFER_BIT);
   glDrawArrays(GL_TRIANGLES, 0, 6);
}

static const char *filt[] = {"NEAREST_MIPMAP_NEAREST", "LINEAR_MIPMAP_NEAREST",
                             "NEAREST_MIPMAP_LINEAR", "LINEAR_MIPMAP_LINEAR"};
static const GLenum fmode[] = {GL_NEAREST_MIPMAP_NEAREST,
                               GL_LINEAR_MIPMAP_NEAREST,
                               GL_NEAREST_MIPMAP_LINEAR,
                               GL_LINEAR_MIPMAP_LINEAR};

int
main(int argc, char **argv)
{
   if (argc > 1)
      N = atoi(argv[1]);
   for (levels = 1; side(levels - 1) > 1; levels++)
      ;
   EGLDisplay d = eglGetDisplay(EGL_DEFAULT_DISPLAY);
   EGLint ca[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE,
                  ES3_BIT, EGL_RED_SIZE, 8, EGL_NONE};
   EGLint pa[] = {EGL_WIDTH, W, EGL_HEIGHT, W, EGL_NONE};
   EGLint xa[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
   EGLConfig c;
   EGLint n;

   if (!eglInitialize(d, NULL, NULL)) {
      printf("eglInitialize failed\n");
      return 1;
   }
   eglBindAPI(EGL_OPENGL_ES_API);
   eglChooseConfig(d, ca, &c, 1, &n);
   EGLSurface s = eglCreatePbufferSurface(d, c, pa);
   EGLContext x = eglCreateContext(d, c, EGL_NO_CONTEXT, xa);

   if (!eglMakeCurrent(d, s, s, x)) {
      printf("no context 0x%x\n", eglGetError());
      return 1;
   }
   GLuint t;
   static unsigned char buf[256 * 256 * 4];

   glGenTextures(1, &t);
   glBindTexture(GL_TEXTURE_CUBE_MAP, t);
   for (int f = 0; f < 6; f++)
      for (int l = 0; l < levels; l++) {
         int side_l = side(l);

         for (int j = 0; j < side_l; j++)
            for (int i = 0; i < side_l; i++)
               texel(f, l, i, j, buf + 4 * (j * side_l + i));
         glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, l, GL_RGBA, side_l,
                      side_l, 0, GL_RGBA, GL_UNSIGNED_BYTE, buf);
      }
   glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
   glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

   GLuint p = prog();

   glUseProgram(p);
   glUniform1i(glGetUniformLocation(p, "s"), 0);
   glActiveTexture(GL_TEXTURE0);

   int total = 0;

   for (int fi = 0; fi < 4; fi++) {
      int bad = 0, cases = 0;

      glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, fmode[fi]);
      for (int l = 0; l < levels; l++) {
         float bias = (float)l;

         if (fi == 3 && l + 1 < levels)
            bias += 0.5f;
         for (int f = 0; f < 6; f++) {
            unsigned char px[4], r[4], r2[4];
            int s0 = side(l), s1 = side(l + 1 < levels ? l + 1 : l);

            draw_face(f, p, bias);
            glReadPixels(W / 2, W / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
            texel(f, l, s0 / 2, s0 / 2, r);
            if (fi == 3 && l + 1 < levels) {
               texel(f, l + 1, s1 / 2, s1 / 2, r2);
               for (int k = 0; k < 4; k++)
                  r[k] = (unsigned char)((r[k] + r2[k]) / 2);
            }
            cases++;
            if (abs(px[0] - r[0]) > 6 || abs(px[1] - r[1]) > 6 ||
                abs(px[2] - r[2]) > 6) {
               if (bad < 4)
                  printf("  %s l%d cara %d gpu %d %d %d ref %d %d %d\n",
                         filt[fi], l, f, px[0], px[1], px[2], r[0], r[1], r[2]);
               bad++;
            }
         }
      }
      printf("N=%2d %-24s %3d de %3d centros distintos\n", N, filt[fi], bad,
             cases);
      total += bad;
   }
   printf("total %d centros distintos\n", total);
   return total != 0;
}