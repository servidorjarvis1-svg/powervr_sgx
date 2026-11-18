/*
 * Copyright © 2026 servidorjarvis1-svg
 * SPDX-License-Identifier: MIT
 */

/*
 * What the ISP's visibility counters hold (docs/GL3.md H5): with a microkernel
 * built UK_VIS=1, every render's completion copies EUR_CR_ISP_VISTEST_VISIBLE0..7
 * into the control block (words 0x37-0x3a, 0x3c-0x3f) and counts renders in
 * 0x35.  Each case is one render into a W x H colour + depth FBO, ended by
 * glFinish, and prints the eight counters and their sum next to the pixels it
 * should have:
 *  1. a clear alone (does the background object count?)
 *  2. a quad over the whole target
 *  3. a quad over its left half
 *  4. a near quad over everything, then a far 32x32 one (depth LESS): hidden
 *  5. the far 32x32 quad first, then the near one
 *  6. the whole quad with a fragment shader that discards x < W/2
 *  7. the whole quad with the colour mask off
 *  8. the whole quad with depth test GL_NEVER
 *
 *   SGX_DEBUG=... sgx_vis [ctlblk path]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>

#define W 256
#define H 128

static const char *ctl = "/sys/kernel/debug/dri/1/ctlblk";

/* the ta3dctl block's 64 words */
static int
read_ctl(unsigned *w)
{
   FILE *f = fopen(ctl, "r");
   char line[256];
   int n = 0, in = 0;

   if (!f)
      return -1;
   while (fgets(line, sizeof line, f) && n < 64) {
      if (!strncmp(line, "ta3dctl", 7)) {
         in = 1;
         continue;
      }
      if (!in)
         continue;
      if (strncmp(line, "  ", 2))
         break;
      char *p = line;
      while (n < 64) {
         char *e;
         unsigned long v = strtoul(p, &e, 16);
         if (e == p)
            break;
         w[n++] = (unsigned)v;
         p = e;
      }
   }
   fclose(f);
   return n == 64 ? 0 : -1;
}

static GLuint
prog(const char *fs_src)
{
   static const char *vs_src =
      "attribute vec4 a;\nvoid main() { gl_Position = a; }\n";
   GLuint p = glCreateProgram();
   const char *src[2] = {vs_src, fs_src};
   GLenum ty[2] = {GL_VERTEX_SHADER, GL_FRAGMENT_SHADER};

   for (int i = 0; i < 2; i++) {
      GLuint s = glCreateShader(ty[i]);
      glShaderSource(s, 1, &src[i], NULL);
      glCompileShader(s);
      glAttachShader(p, s);
   }
   glBindAttribLocation(p, 0, "a");
   glLinkProgram(p);
   return p;
}

/* a quad over pixels [x0, x1) x [y0, y1) at depth z (NDC) */
static void
quad(int x0, int y0, int x1, int y1, float z)
{
   float l = 2.0f * x0 / W - 1, r = 2.0f * x1 / W - 1;
   float b = 2.0f * y0 / H - 1, t = 2.0f * y1 / H - 1;
   const float v[] = {l, b, z, 1, r, b, z, 1, l, t, z, 1, r, t, z, 1};

   glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, v);
   glEnableVertexAttribArray(0);
   glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static unsigned before[64];

static void
start(void)
{
   glFinish();
   read_ctl(before);
   glClearColor(0, 0, 0, 1);
   glClearDepthf(1);
   glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

static void
report(const char *what, long expect)
{
   static const int words[8] = {0x37, 0x38, 0x39, 0x3a, 0x3c, 0x3d, 0x3e, 0x3f};
   unsigned w[64];
   unsigned long sum = 0;

   glFinish();
   if (read_ctl(w)) {
      printf("%-40s cannot read %s\n", what, ctl);
      return;
   }
   printf("%-40s renders +%u  vis", what, w[0x35] - before[0x35]);
   for (int i = 0; i < 8; i++) {
      printf(" %u", w[words[i]]);
      sum += w[words[i]];
   }
   printf("  sum %lu  expect %ld\n", sum, expect);
}

int
main(int argc, char **argv)
{
   if (argc > 1)
      ctl = argv[1];
   EGLDisplay d = eglGetDisplay(EGL_DEFAULT_DISPLAY);
   EGLint maj, min, n = 0;
   EGLConfig cfg;

   if (!eglInitialize(d, &maj, &min)) {
      printf("eglInitialize failed\n");
      return 1;
   }
   eglBindAPI(EGL_OPENGL_ES_API);
   const EGLint ca[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE,
                        EGL_PBUFFER_BIT, EGL_NONE};
   eglChooseConfig(d, ca, &cfg, 1, &n);
   const EGLint xa[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
   EGLContext c = eglCreateContext(d, cfg, EGL_NO_CONTEXT, xa);
   if (c == EGL_NO_CONTEXT ||
       !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) {
      printf("no context 0x%x\n", eglGetError());
      return 1;
   }
   GLuint ct, rb, fb;
   glGenTextures(1, &ct);
   glBindTexture(GL_TEXTURE_2D, ct);
   glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                NULL);
   glGenRenderbuffers(1, &rb);
   glBindRenderbuffer(GL_RENDERBUFFER, rb);
   glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, W, H);
   glGenFramebuffers(1, &fb);
   glBindFramebuffer(GL_FRAMEBUFFER, fb);
   glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                          ct, 0);
   glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                             GL_RENDERBUFFER, rb);
   if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
      printf("FBO incomplete\n");
      return 1;
   }
   glViewport(0, 0, W, H);
   GLuint plain = prog("void main() { gl_FragColor = vec4(1.0); }\n");
   GLuint half = prog("precision highp float;\n"
                      "void main() { if (gl_FragCoord.x < 128.0) discard;\n"
                      " gl_FragColor = vec4(1.0); }\n");
   glUseProgram(plain);
   glEnable(GL_DEPTH_TEST);
   glDepthFunc(GL_LESS);

   start();
   report("1 clear alone", 0);

   start();
   quad(0, 0, W, H, 0.0f);
   report("2 whole quad", (long)W * H);

   start();
   quad(0, 0, W / 2, H, 0.0f);
   report("3 left half", (long)W * H / 2);

   start();
   quad(0, 0, W, H, -0.5f);
   quad(16, 16, 48, 48, 0.5f);
   report("4 near whole, then far 32x32 (hidden)", (long)W * H);

   start();
   quad(16, 16, 48, 48, 0.5f);
   quad(0, 0, W, H, -0.5f);
   report("5 far 32x32 first, then near whole", (long)W * H + 32 * 32);

   start();
   glUseProgram(half);
   quad(0, 0, W, H, 0.0f);
   glUseProgram(plain);
   report("6 whole quad, discard x < 128", (long)W * H / 2);

   start();
   glColorMask(0, 0, 0, 0);
   quad(0, 0, W, H, 0.0f);
   glColorMask(1, 1, 1, 1);
   report("7 whole quad, colour mask off", (long)W * H);

   start();
   glDepthFunc(GL_NEVER);
   quad(0, 0, W, H, 0.0f);
   glDepthFunc(GL_LESS);
   report("8 whole quad, depth NEVER", 0);
   return 0;
}
