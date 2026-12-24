#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <pl/Mod.hpp>
#include <pl/memory/Hook.hpp>
#include <aaudio/AAudio.h>
#include <chrono>
#include <cmath>
#include <thread>
#include <vector>
#include <cstdlib>

namespace {
using Swap = EGLBoolean (*)(EGLDisplay, EGLSurface);
Swap gOriginal = nullptr;
GLuint gProg = 0, gTex = 0;

// 1 respiracao, 2 batidas, 3 estalo, 4 grito
void play(int kind) {
  std::thread([kind] {
    const int R = 22050;
    const float secs = kind == 1 ? 3.5f : kind == 2 ? 1.8f : kind == 3 ? 0.3f : 1.5f;
    std::vector<float> a(static_cast<size_t>(R * secs));
    float low = 0;
    unsigned x = 1234;
    for (size_t i = 0; i < a.size(); ++i) {
      const float t = static_cast<float>(i) / R;
      x = x * 1103515245u + 12345u;
      const float n = static_cast<float>((x >> 16) & 0x7fff) / 16384.0f - 1.0f;
      low += (n - low) * 0.08f;
      float v = 0;
      if (kind == 1) { const float e = std::fmax(0.0f, std::sin(t * 3.6f)); v = low * e * e * 0.9f; }
      if (kind == 2) { const float u = std::fmod(t, 0.6f); v = (std::sin(u * 440.0f) + low * 2) * std::exp(-u * 16) * 0.5f; }
      if (kind == 3) v = n * ((x >> 20) % 3 == 0 ? 0.25f : 0.0f);
      if (kind == 4) {
        const float w = 30 * std::sin(t * 70);
        for (float f : {397.0f, 421.0f, 903.0f, 1337.0f}) v += std::sin(6.2832f * f * t + w * f / 900) > 0 ? 0.11f : -0.11f;
        v = (v + n * 0.2f) * std::fmin(1.0f, t * 40) * std::exp(-t * 1.1f);
      }
      a[i] = std::fmax(-0.7f, std::fmin(0.7f, v));
    }
    AAudioStreamBuilder *b = nullptr;
    AAudioStream *st = nullptr;
    if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return;
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setChannelCount(b, 1);
    AAudioStreamBuilder_setSampleRate(b, R);
    const aaudio_result_t res = AAudioStreamBuilder_openStream(b, &st);
    AAudioStreamBuilder_delete(b);
    if (res != AAUDIO_OK) return;
    AAudioStream_requestStart(st);
    size_t done = 0;
    while (done < a.size()) {
      const auto n = AAudioStream_write(st, a.data() + done, static_cast<int32_t>(a.size() - done), 2000000000LL);
      if (n <= 0) break;
      done += static_cast<size_t>(n);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    AAudioStream_requestStop(st);
    AAudioStream_close(st);
  }).detach();
}
EGLContext gCtx = EGL_NO_CONTEXT;

const char *VS = R"(attribute vec2 p; varying vec2 uv;
void main(){ uv = p*0.5+0.5; gl_Position = vec4(p,0.0,1.0); })";

// fx: 1 faixas deslocadas, 2 espelho, 3 olhos, 4 silhueta, 5 interface respirando, 6 rosto
const char *FS = R"(precision mediump float; varying vec2 uv;
uniform sampler2D tex; uniform float t, k, dread, aspect, seed, near; uniform int fx;
float ell(vec2 c, vec2 r){ return length((uv-c)*vec2(aspect,1.0)/r); }
void main(){
  vec2 q = uv;
  if(fx==1){ float b=floor(uv.y*24.0); float n=fract(sin(b*91.7+seed)*437.5); if(n>0.7) q.x+=(n-0.85)*0.25*k; }
  if(fx==2) q.x = 1.0-q.x;
  if(fx==5) q = (q-0.5)*(1.0-0.08*k)+0.5;
  vec3 c = texture2D(tex,q).rgb;
  float g = dot(c, vec3(0.3,0.59,0.11));
  c = mix(c, vec3(g), dread*0.6);
  float v = smoothstep(0.35,0.95,length(uv-0.5));
  c *= 1.0 - v*dread*(0.8+0.2*sin(t*1.3));
  vec2 o = vec2(0.12+0.76*fract(seed*0.37), 0.35+0.4*fract(seed*0.71));
  if(fx==3){
    c *= 1.0-0.6*k;
    float e = min(ell(o,vec2(0.008)), ell(o+vec2(0.04/aspect,0.0),vec2(0.008)));
    c = mix(c, vec3(0.9,0.9,0.8), (1.0-smoothstep(0.6,1.2,e))*k);
  }
  if(fx==4){
    float x = fract(seed)>0.5 ? 1.0-0.07*near : 0.07*near;
    float b = min(ell(vec2(x,0.22),vec2(0.05,0.42)*near), ell(vec2(x,0.22+0.46*near),vec2(0.06,0.09)*near));
    c = mix(c, vec3(0.01), (1.0-smoothstep(0.85,1.05,b))*k);
  }
  if(fx==7) c *= 1.0-0.97*k;
  if(fx==6){
    c *= 1.0-k;
    float h = 1.0-smoothstep(0.97,1.03, ell(vec2(0.5,0.5),vec2(0.3,0.46)));
    c = mix(c, vec3(0.72,0.69,0.64), h*k);
    float e = min(ell(vec2(0.5-0.11/aspect,0.58),vec2(0.07,0.09)), ell(vec2(0.5+0.11/aspect,0.58),vec2(0.07,0.09)));
    float m = ell(vec2(0.5,0.27),vec2(0.09,0.14));
    c = mix(c, vec3(0.0), (1.0-smoothstep(0.9,1.1,min(e,m)))*k);
    c = mix(c, vec3(0.9), (1.0-smoothstep(0.7,1.3,ell(vec2(0.5-0.1/aspect,0.57),vec2(0.008))))*k);
  }
  gl_FragColor = vec4(c,1.0);
})";

GLuint compile(GLenum type, const char *src) {
  GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, nullptr);
  glCompileShader(s);
  return s;
}
void setup() {
  gProg = glCreateProgram();
  glAttachShader(gProg, compile(GL_VERTEX_SHADER, VS));
  glAttachShader(gProg, compile(GL_FRAGMENT_SHADER, FS));
  glBindAttribLocation(gProg, 0, "p");
  glLinkProgram(gProg);
  glGenTextures(1, &gTex);
}

double now() {
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

void draw(int w, int h) {
  static double next = 8, begin = 0, len = 0;
  static int fx = 0;
  static float seed = 1;
  static int faces = 0, visits = 0;
  static double lastFace = 0;
  const double t = now();
  const float dread = t < 90 ? 0.15f : t < 240 ? 0.35f : t < 480 ? 0.55f : 0.8f;
  if (t >= next) {
    const bool wasDark = fx == 7;
    begin = t;
    seed = 1.0f + (std::rand() % 1000) / 37.0f;
    if (t > 420 && (faces == 0 || (wasDark && t - lastFace > 180))) { fx = 6; len = 1.4; ++faces; lastFace = t; }
    else if (t < 90) { fx = 5; len = 2.0; }
    else if (t < 240) { fx = std::rand() % 2 ? 3 : 4; len = 2.5; }
    else { const int c[] = {1, 3, 4, 4, 7, 2}; fx = c[std::rand() % 6]; len = fx == 1 ? 0.5 : fx == 2 ? 0.8 : fx == 7 ? 6.0 : 3.0; }
    if (fx == 4) ++visits;
    if (fx == 1) play(3);
    if (fx == 3 || fx == 7) play(1);
    if (fx == 4) play(2);
    if (fx == 6) play(4);
    const int gap = t < 90 ? 25 : t < 240 ? 28 : t < 480 ? 20 : 14;
    next = t + gap + std::rand() % gap;
    if (fx == 7 && t > 420) next = t + len;
  }
  float k = 0;
  if (t < begin + len) k = fx == 6 ? 1.0f : static_cast<float>((t - begin) / len < 0.8 ? 1.0 : (1 - (t - begin) / len) * 5);
  else fx = 0;

  GLint prog, unit, tex, sampler, vao, vbo, fbo, vp[4];
  GLboolean mask[4];
  glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
  glGetIntegerv(GL_ACTIVE_TEXTURE, &unit);
  glActiveTexture(GL_TEXTURE0);
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex);
  glGetIntegerv(GL_SAMPLER_BINDING, &sampler);
  glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
  glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &vbo);
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
  glGetIntegerv(GL_VIEWPORT, vp);
  glGetBooleanv(GL_COLOR_WRITEMASK, mask);
  const GLenum caps[] = {GL_BLEND, GL_DEPTH_TEST, GL_SCISSOR_TEST, GL_CULL_FACE, GL_STENCIL_TEST};
  GLboolean was[5];
  for (int i = 0; i < 5; ++i) { was[i] = glIsEnabled(caps[i]); glDisable(caps[i]); }

  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, w, h);
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  glBindSampler(0, 0);
  glBindTexture(GL_TEXTURE_2D, gTex);
  glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 0, 0, w, h, 0);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

  static const GLfloat quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  GLint on;
  glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &on);
  GLint size, type, norm, stride, buf;
  void *ptr;
  glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_SIZE, &size);
  glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_TYPE, &type);
  glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_NORMALIZED, &norm);
  glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_STRIDE, &stride);
  glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &buf);
  glGetVertexAttribPointerv(0, GL_VERTEX_ATTRIB_ARRAY_POINTER, &ptr);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
  glUseProgram(gProg);
  auto loc = [](const char *n) { return glGetUniformLocation(gProg, n); };
  glUniform1i(loc("tex"), 0);
  glUniform1i(loc("fx"), fx);
  glUniform1f(loc("t"), static_cast<float>(t));
  glUniform1f(loc("k"), k);
  glUniform1f(loc("dread"), dread);
  glUniform1f(loc("seed"), seed);
  glUniform1f(loc("near"), std::fmin(1.0f + visits * 0.22f, 2.6f));
  glUniform1f(loc("aspect"), static_cast<float>(w) / h);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

  glBindBuffer(GL_ARRAY_BUFFER, buf);
  glVertexAttribPointer(0, size, type, norm, stride, ptr);
  if (!on) glDisableVertexAttribArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, vbo);
  glBindVertexArray(vao);
  glUseProgram(prog);
  glBindTexture(GL_TEXTURE_2D, tex);
  glBindSampler(0, sampler);
  glActiveTexture(unit);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glViewport(vp[0], vp[1], vp[2], vp[3]);
  glColorMask(mask[0], mask[1], mask[2], mask[3]);
  for (int i = 0; i < 5; ++i) if (was[i]) glEnable(caps[i]);
}

EGLBoolean swapHook(EGLDisplay d, EGLSurface s) {
  EGLint w = 0, h = 0;
  eglQuerySurface(d, s, EGL_WIDTH, &w);
  eglQuerySurface(d, s, EGL_HEIGHT, &h);
  const EGLContext ctx = eglGetCurrentContext();
  if (w > 600 && h > 300 && ctx != EGL_NO_CONTEXT) {
    if (ctx != gCtx) { gCtx = ctx; setup(); }
    draw(w, h);
  }
  return gOriginal(d, s);
}
}  // namespace

class Vaga {
public:
  static Vaga &instance() { static Vaga v; return v; }
  Vaga() : mSelf(*ll::mod::NativeMod::current()) {}
  bool load() { return true; }
  bool enable() {
    mHook = pl::memory::HookHandle(reinterpret_cast<void *>(&eglSwapBuffers),
                                   reinterpret_cast<void *>(&swapHook),
                                   reinterpret_cast<void **>(&gOriginal));
    if (!mHook.installed()) mSelf.getLogger().warn("hook falhou");
    return true;
  }
  bool disable() { mHook.reset(); return true; }

private:
  ll::mod::NativeMod &mSelf;
  pl::memory::HookHandle mHook;
};

PL_REGISTER_MOD(Vaga, Vaga::instance())
