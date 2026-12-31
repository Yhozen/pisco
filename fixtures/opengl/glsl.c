// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/opengl/glsl.c: a part of scene.c: what OpenGL 2.1 and GL_EXT_framebuffer_object add. Colours a byte holds
// exactly: 0.2 is 33, 0.4 66, 0.6 99, 0.8 cc. The clear's colour is 204080.
//   glsl       a program of two GLSL shaders: an attribute at a place of our own, a matrix given by rows and by columns,
//              an element of an array of uniforms, gl_FragCoord, gl_FrontFacing, a sampler on unit 1
//   asked      a uniform no code names, how many there are, one set with no program
//   target     a texture drawn into: its lowest row is the first; the scissor, gl_FragCoord, gl_FrontFacing, culling, a
//              depth buffer; the texture drawn into the window; a part of it copied into another
//   no alpha   a GL_RGB texture drawn into: its alpha stays 1
//   incomplete nothing attached; two sizes
//   equations  what is there less what is drawn, the other way round, the greatest, the least; two functions at once
//   levels     glGenerateMipmapEXT: the middle of four texels
//   made       GL_GENERATE_MIPMAP: the smaller levels as level 0 is given, changed and copied into
//   fixed      a program that reads gl_Vertex, gl_Color and two units' coordinates beside an attribute of its own: from
//              the arrays of glVertexPointer and its kin, then from the current values; a varying it only declares
//   depth texture  one as a framebuffer object's depth buffer, then taken off; a depth function there is none of changes nothing
//   lod        a smaller level of a texture, and the first where GL_TEXTURE_MAX_LOD is 0; levels and a depth texture
//   packed     a texel as one 32-bit number, its first component in the highest byte or the lowest
//   once       an argument is computed once; glBegin with a program; a link takes the shader as it was compiled
//   values     what a macro in its own argument and sums in parentheses give; a constant with a varying's name
//   left       a loop that only discard ends, and FLT_MAX
//   kept       a depth buffer beside a texture that gets more levels
//   mirrored   GL_MIRRORED_REPEAT
//   pixel buffers  a texture's pixels from a buffer object, and pixels read into one
//   one of two  a framebuffer object with a depth buffer only, and with a stencil buffer only
//   reference  the alpha test with a program and without: bytes are compared
//   counts     below 0
//   deleted    a texture and a depth buffer deleted while the framebuffer object they are in is bound
#include "scene.h"
static GLuint (APIENTRY *create_shader)(GLenum), (APIENTRY *create_program)(void);
static void (APIENTRY *shader_source)(GLuint, GLsizei, const char *const *, const GLint *), (APIENTRY *compile_shader)(GLuint), (APIENTRY *attach_shader)(GLuint, GLuint), (APIENTRY *link_program)(GLuint), (APIENTRY *use_program)(GLuint);
static void (APIENTRY *get_shader)(GLuint, GLenum, GLint *), (APIENTRY *get_program)(GLuint, GLenum, GLint *), (APIENTRY *shader_log)(GLuint, GLsizei, GLsizei *, char *);
static void (APIENTRY *attribute2f)(GLuint, GLfloat, GLfloat);
static void (APIENTRY *bind_attribute)(GLuint, GLuint, const char *);
static GLint (APIENTRY *uniform_location)(GLuint, const char *);
static void (APIENTRY *uniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat), (APIENTRY *uniform1i)(GLint, GLint), (APIENTRY *uniform_matrix)(GLint, GLsizei, GLboolean, const GLfloat *);
static void (APIENTRY *attribute_pointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void *), (APIENTRY *attribute_on)(GLuint), (APIENTRY *attribute_off)(GLuint);
static void (APIENTRY *active_texture)(GLenum);
static void (APIENTRY *gen_framebuffers)(GLsizei, GLuint *), (APIENTRY *bind_framebuffer)(GLenum, GLuint), (APIENTRY *framebuffer_texture)(GLenum, GLenum, GLenum, GLuint, GLint);
static void (APIENTRY *gen_renderbuffers)(GLsizei, GLuint *), (APIENTRY *bind_renderbuffer)(GLenum, GLuint), (APIENTRY *renderbuffer_storage)(GLenum, GLenum, GLsizei, GLsizei), (APIENTRY *framebuffer_renderbuffer)(GLenum, GLenum, GLenum, GLuint);
static GLenum (APIENTRY *framebuffer_status)(GLenum);
static void (APIENTRY *generate_mipmap)(GLenum);
static void (APIENTRY *blend_equation)(GLenum), (APIENTRY *blend_separate)(GLenum, GLenum, GLenum, GLenum);
enum { FRAMEBUFFER = 0x8D40, RENDERBUFFER = 0x8D41, COLOR = 0x8CE0, DEPTH = 0x8D00 };

static GLuint shader(GLenum kind, const char *text) { GLuint s = create_shader(kind); shader_source(s, 1, &text, 0); compile_shader(s); return s; }
static GLuint program(const char *vertex, const char *fragment) {
  GLuint p = create_program(); GLint ok = 0;
  attach_shader(p, shader(0x8B31, vertex)); attach_shader(p, shader(0x8B30, fragment)); bind_attribute(p, 3, "place"); link_program(p); get_program(p, 0x8B82, &ok);   // GL_LINK_STATUS
  if (!ok) { out("opengl: a program does not link\n"); ExitProcess(1); }
  return p;
}
// a square of -1..1 cut to x0..x1, y0..y1 (parts of the target from 0 to 1), z the third coordinate, counter-clockwise
static void square(float x0, float y0, float x1, float y1, float z) {
  float v[4][3] = {{2 * x0 - 1, 2 * y0 - 1, z}, {2 * x1 - 1, 2 * y0 - 1, z}, {2 * x1 - 1, 2 * y1 - 1, z}, {2 * x0 - 1, 2 * y1 - 1, z}};
  attribute_pointer(3, 3, GL_FLOAT, 0, 0, v); attribute_on(3); glDrawArrays(GL_TRIANGLE_FAN, 0, 4); attribute_off(3);
}
static unsigned alpha(int x, int y) { unsigned char p[4] = {0}; glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, p); return p[3]; }
static void nearest(void) { glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST); }

static const char vertex[] =
  "#version 120\n"
  "attribute vec3 place; uniform mat4 where; varying vec2 at;\n"
  "void main() { at = place.xy * 0.5 + 0.5; gl_Position = where * vec4(place, 1.0); }\n";
static const char colors[] =
  "uniform vec4 color[3]; uniform float unused;\n"
  "void main() { gl_FragColor = color[1] + color[2]; }\n";
static const char coordinates[] = "void main() { gl_FragColor = vec4(floor(gl_FragCoord.xy) / 255.0, 0.0, 1.0); }\n";
static const char facing[] = "void main() { gl_FragColor = gl_FrontFacing ? vec4(0.0, 1.0, 0.0, 1.0) : vec4(1.0, 0.0, 0.0, 1.0); }\n";
static const char fixed[] =
  "attribute vec3 place; varying vec4 mixed;\n"
  "void main() { gl_Position = gl_Vertex; mixed = vec4(gl_MultiTexCoord0.x + place.x, gl_MultiTexCoord4.y, gl_Color.b, 1.0); }\n";
static const char mixed[] = "varying vec4 mixed; varying vec2 nowhere; void main() { gl_FragColor = mixed; }\n";
static const char textured[] = "#version 110\nuniform sampler2D image; varying vec2 at;\nvoid main() { gl_FragColor = texture2D(image, at); }\n";

void glsl(int mistake) {
  create_shader = ext("glCreateShader"); create_program = ext("glCreateProgram"); shader_source = ext("glShaderSource"); compile_shader = ext("glCompileShader"); attach_shader = ext("glAttachShader");
  link_program = ext("glLinkProgram"); use_program = ext("glUseProgram"); get_shader = ext("glGetShaderiv"); get_program = ext("glGetProgramiv"); shader_log = ext("glGetShaderInfoLog"); bind_attribute = ext("glBindAttribLocation");
  uniform_location = ext("glGetUniformLocation"); uniform4f = ext("glUniform4f"); uniform1i = ext("glUniform1i"); uniform_matrix = ext("glUniformMatrix4fv");
  attribute2f = ext("glVertexAttrib2f"); attribute_pointer = ext("glVertexAttribPointer"); attribute_on = ext("glEnableVertexAttribArray"); attribute_off = ext("glDisableVertexAttribArray"); active_texture = ext("glActiveTexture");
  gen_framebuffers = ext("glGenFramebuffersEXT"); bind_framebuffer = ext("glBindFramebufferEXT"); framebuffer_texture = ext("glFramebufferTexture2DEXT"); framebuffer_status = ext("glCheckFramebufferStatusEXT");
  gen_renderbuffers = ext("glGenRenderbuffersEXT"); bind_renderbuffer = ext("glBindRenderbufferEXT"); renderbuffer_storage = ext("glRenderbufferStorageEXT"); framebuffer_renderbuffer = ext("glFramebufferRenderbufferEXT");
  generate_mipmap = ext("glGenerateMipmapEXT"); blend_equation = ext("glBlendEquation"); blend_separate = ext("glBlendFuncSeparate");
  glDisable(GL_TEXTURE_2D); glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_ALPHA_TEST); glColor4ub(255, 255, 255, 255);
  while (glGetError()) {}

  // glsl: the matrix moves by half the window to the right, given by columns (its last four), then by rows
  static const float same[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, columns[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 0, 0, 1}, rows[16] = {1, 0, 0, 1, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  GLuint flat = program(vertex, colors), places = program(vertex, coordinates), sides = program(vertex, facing), image = program(vertex, textured), all[4] = {flat, places, sides, image};
  for (int i = 0; i < 4; i++) { use_program(all[i]); uniform_matrix(uniform_location(all[i], "where"), 1, 0, same); }
  clear(); use_program(flat);
  GLint where = uniform_location(flat, "where"), color = uniform_location(flat, "color[1]");
  uniform4f(color, 0.2f, 0.2f, 0.2f, 0.5f); uniform4f(uniform_location(flat, "color[2]"), 0, 0.2f, 0.4f, 0.5f);   // 0.2 0.4 0.6
  square(0, 0, 0.25f, 0.25f, 0);
  uniform_matrix(where, 1, 0, columns); square(0, 0.25f, 0.25f, 0.5f, 0);   // at x 64..95, y 32..63
  uniform_matrix(where, 1, 1, rows); square(0, 0.5f, 0.25f, 0.75f, 0);      // at x 64..95, y 64..95
  sprintf(line, "opengl: glsl %06x %06x, by columns %06x %06x, by rows %06x %06x", px(8, 8), px(40, 8), px(72, 40), px(8, 40), px(72, 72), px(8, 72)); out(line);
  use_program(places); square(0, 0, 1, 1, 0); sprintf(line, ", at %06x %06x", px(20, 100), px(100, 20)); out(line);
  use_program(sides); square(0, 0, 1, 1, 0); sprintf(line, ", front %06x", px(8, 8)); out(line);
  glFrontFace(GL_CW); square(0, 0, 1, 1, 0); glFrontFace(GL_CCW); sprintf(line, ", back %06x", px(8, 8)); out(line);
  // four texels: ff0000 and 00ff00 in the first row, the lowest, 0000ff and ffff00 above
  static const unsigned char four[12] = {255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 0};
  active_texture(0x84C1); texture(2, 2, four); active_texture(0x84C0);
  use_program(image); uniform1i(uniform_location(image, "image"), 1); square(0, 0, 1, 1, 0);
  sprintf(line, ", image %06x %06x %06x %06x\n", px(8, 8), px(100, 8), px(8, 100), px(100, 100)); out(line);

  // asked: "unused" is no uniform of the program; it has two, the matrix and the array
  GLint count = 0;
  use_program(flat); GLint none = uniform_location(flat, "unused"); get_program(flat, 0x8B86, &count);   // GL_ACTIVE_UNIFORMS
  uniform4f(-1, 1, 1, 1, 1); GLenum quiet = glGetError();
  use_program(0); uniform4f(color, 1, 1, 1, 1); GLenum error = glGetError();
  sprintf(line, "opengl: asked %d, %d, errors %04x %04x\n", (int)none, (int)count, quiet, error); out(line);
  if (mistake) {
    GLint ok = 1; char text[128] = ""; GLsizei n = 0;
    GLuint wrong = shader(0x8B30, "void main() { gl_FragColor = nothing; }\n"); get_shader(wrong, 0x8B81, &ok); shader_log(wrong, sizeof text, &n, text);   // GL_COMPILE_STATUS
    sprintf(line, "opengl: a shader's mistake: compiled %d, %s\n", (int)ok, n > 0 && text[0] ? "with a log" : "without a log"); out(line);
  }

  // target: 64x64, red, its lower half 336699, blue where the scissor lets a clear through
  GLuint target, copy, plain, framebuffer[2], depth;
  glGenTextures(1, &target); glBindTexture(GL_TEXTURE_2D, target); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0); nearest();
  gen_framebuffers(2, framebuffer); bind_framebuffer(FRAMEBUFFER, framebuffer[0]);
  GLenum empty = framebuffer_status(FRAMEBUFFER);
  framebuffer_texture(FRAMEBUFFER, COLOR, GL_TEXTURE_2D, target, 0); GLenum complete = framebuffer_status(FRAMEBUFFER);
  glViewport(0, 0, 64, 64); glClearColor(1, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
  use_program(flat); uniform_matrix(where, 1, 0, same); square(0, 0, 1, 0.5f, 0);
  glEnable(GL_SCISSOR_TEST); glScissor(0, 48, 16, 16); glClearColor(0, 0, 1, 1); glClear(GL_COLOR_BUFFER_BIT); glDisable(GL_SCISSOR_TEST);
  sprintf(line, "opengl: target %06x %06x %06x %06x", px(8, 8), px(56, 56), px(8, 60), px(8, 40)); out(line);
  // the lower right quarter of it by a front face, with back faces culled, and where a pixel is; then the other way round
  glEnable(GL_CULL_FACE); use_program(places); square(0.5f, 0, 1, 0.5f, 0); sprintf(line, ", at %06x", px(40, 10)); out(line);
  use_program(sides); square(0.5f, 0.5f, 1, 1, 0); glDisable(GL_CULL_FACE); sprintf(line, ", front %06x", px(40, 40)); out(line);
  glFrontFace(GL_CW); square(0.5f, 0.5f, 1, 1, 0); glFrontFace(GL_CCW); sprintf(line, ", back %06x", px(40, 40)); out(line);
  // a depth buffer: the nearer square stays (z -0.5), the farther one is seen beside it
  gen_renderbuffers(1, &depth); bind_renderbuffer(RENDERBUFFER, depth); renderbuffer_storage(RENDERBUFFER, 0x81A6, 64, 64); framebuffer_renderbuffer(FRAMEBUFFER, DEPTH, RENDERBUFFER, depth);   // GL_DEPTH_COMPONENT24
  glClear(GL_DEPTH_BUFFER_BIT); glEnable(GL_DEPTH_TEST); use_program(flat); square(0.5f, 0.5f, 0.75f, 1, -0.5f); use_program(sides); square(0.5f, 0.5f, 1, 1, 0.5f); glDisable(GL_DEPTH_TEST);
  sprintf(line, ", depth %06x %06x\n", px(40, 40), px(56, 40)); out(line);
  // its lower 32x32 left corner and what is above it copied: 336699 below, ff0000 above
  glGenTextures(1, &copy); glBindTexture(GL_TEXTURE_2D, copy); glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 0, 16, 32, 32, 0); nearest();
  bind_framebuffer(FRAMEBUFFER, 0); use_program(0); glViewport(0, 0, N, N); clear();
  glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, target); quad(0, 0, 64, 64); glBindTexture(GL_TEXTURE_2D, copy); quad(64, 0, 96, 32); glDisable(GL_TEXTURE_2D);
  sprintf(line, "opengl: in the window %06x %06x %06x %06x, copied %06x %06x, beside %06x\n", px(8, 8), px(8, 40), px(8, 60), px(56, 40), px(72, 8), px(72, 24), px(100, 100)); out(line);

  // no alpha: a GL_RGB target cleared to an alpha of 0 and drawn into with one of 0.4
  glGenTextures(1, &plain); glBindTexture(GL_TEXTURE_2D, plain); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, 32, 32, 0, GL_RGB, GL_UNSIGNED_BYTE, 0); nearest();
  bind_framebuffer(FRAMEBUFFER, framebuffer[1]); framebuffer_texture(FRAMEBUFFER, COLOR, GL_TEXTURE_2D, plain, 0); glViewport(0, 0, 32, 32);
  glClearColor(0, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT); use_program(flat); uniform4f(color, 0.2f, 0.2f, 0.2f, -0.1f); square(0, 0, 0.5f, 1, 0);
  sprintf(line, "opengl: no alpha %06x %02x, %06x %02x", px(8, 8), alpha(8, 8), px(24, 8), alpha(24, 8)); out(line);
  framebuffer_renderbuffer(FRAMEBUFFER, DEPTH, RENDERBUFFER, depth); GLenum sizes = framebuffer_status(FRAMEBUFFER);
  sprintf(line, ", incomplete %04x %04x, complete %04x\n", empty, sizes, complete); out(line);
  bind_framebuffer(FRAMEBUFFER, 0); glViewport(0, 0, N, N);

  // equations, on 204080: 102030 taken from it; 204080 taken from 6060a0; the greater of it and 303030; the lesser.
  // Then the colour by (1, 0) and the alpha by (0, 1): the colour drawn, 102030
  // First, what glPushAttrib(GL_COLOR_BUFFER_BIT) keeps of them: an equation and the alpha's function
  GLint kept[2] = {0};
  glPushAttrib(GL_COLOR_BUFFER_BIT); blend_equation(0x8008); blend_separate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE); glPopAttrib(); glGetIntegerv(0x8009, &kept[0]); glGetIntegerv(0x80CA, &kept[1]);   // GL_BLEND_EQUATION, GL_BLEND_DST_ALPHA
  clear(); use_program(0); glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE);
  blend_equation(0x800B); glColor3ub(0x10, 0x20, 0x30); quad(0, 0, 16, 16);     // GL_FUNC_REVERSE_SUBTRACT
  blend_equation(0x800A); glColor3ub(0x60, 0x60, 0xA0); quad(16, 0, 32, 16);    // GL_FUNC_SUBTRACT
  glBlendFunc(GL_ZERO, GL_ZERO); glColor3ub(0x30, 0x30, 0x30);                   // (which the next two do not read)
  blend_equation(0x8008); quad(32, 0, 48, 16); blend_equation(0x8007); quad(48, 0, 64, 16);   // GL_MAX, GL_MIN
  blend_equation(0x8006); blend_separate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE); glColor4ub(0x10, 0x20, 0x30, 0x40); quad(64, 0, 80, 16);
  glDisable(GL_BLEND); glBlendFunc(GL_ONE, GL_ZERO); glColor4ub(255, 255, 255, 255);
  sprintf(line, "opengl: equations %06x %06x %06x %06x, two functions %06x %02x, kept %04x %x\n", px(8, 8), px(24, 8), px(40, 8), px(56, 8), px(72, 8), alpha(72, 8), (unsigned)kept[0], (unsigned)kept[1]); out(line);

  // levels: 40 40 80 80 is 60 in the middle, on a quarter of the texture's size
  static const unsigned char gray[12] = {0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80};
  texture(2, 2, gray); generate_mipmap(GL_TEXTURE_2D); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
  glEnable(GL_TEXTURE_2D); quad(8, 8, 9, 9); quad(16, 0, 32, 16);
  sprintf(line, "opengl: levels made %06x, the first %06x %06x\n", px(8, 8), px(20, 4), px(20, 12)); out(line);

  // made: GL_GENERATE_MIPMAP does the same when level 0 is given, 60; when it is changed, 30; and when the window is
  // copied into it, 60 (where the square above goes from 40 to 80)
  static const unsigned char darker[12] = {0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40}; GLuint makes; GLint made = 0;
  glGenTextures(1, &makes); glBindTexture(GL_TEXTURE_2D, makes); glTexParameteri(GL_TEXTURE_2D, 0x8191, 1); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST); glGetTexParameteriv(GL_TEXTURE_2D, 0x8191, &made);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 2, 2, 0, GL_RGB, GL_UNSIGNED_BYTE, gray); quad(40, 8, 41, 9);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 2, 2, GL_RGB, GL_UNSIGNED_BYTE, darker); glPixelStorei(GL_UNPACK_ALIGNMENT, 4); quad(48, 8, 49, 9);
  glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 18, 7, 2, 2, 0); quad(56, 8, 57, 9);
  sprintf(line, "opengl: made by the parameter %06x %06x %06x, asked %d, errors %04x\n", px(40, 8), px(48, 8), px(56, 8), (int)made, glGetError()); out(line);

  // fixed: 0.2 of unit 0, 0.4 of unit 4 and the colour's blue 99; then 0.2 and the attribute's 0.2, and the current 0.8
  // and 33. gl_Vertex is attribute 0 without being one a program can ask for
  void (APIENTRY *client_active)(GLenum) = ext("glClientActiveTexture"), (APIENTRY *coordinates_of)(GLenum, GLfloat, GLfloat) = ext("glMultiTexCoord2f");
  GLint (APIENTRY *attribute_location)(GLuint, const char *) = ext("glGetAttribLocation");
  static const float corners[8] = {-1, -1, 1, -1, 1, 1, -1, 1}, unit0[8] = {0.2f, 0, 0.2f, 0, 0.2f, 0, 0.2f, 0}, unit4[8] = {0, 0.4f, 0, 0.4f, 0, 0.4f, 0, 0.4f};
  static const unsigned char blue[16] = {0, 0, 0x99, 255, 0, 0, 0x99, 255, 0, 0, 0x99, 255, 0, 0, 0x99, 255};
  static const float own[12] = {0.2f, 0, 0, 0.2f, 0, 0, 0.2f, 0, 0, 0.2f, 0, 0};
  GLuint fixes = program(fixed, mixed); clear(); use_program(fixes);
  glVertexPointer(2, GL_FLOAT, 0, corners); glEnableClientState(GL_VERTEX_ARRAY); glColorPointer(4, GL_UNSIGNED_BYTE, 0, blue); glEnableClientState(GL_COLOR_ARRAY);
  client_active(0x84C4); glTexCoordPointer(2, GL_FLOAT, 0, unit4); glEnableClientState(GL_TEXTURE_COORD_ARRAY);
  client_active(0x84C0); glTexCoordPointer(2, GL_FLOAT, 0, unit0); glEnableClientState(GL_TEXTURE_COORD_ARRAY);
  glDrawArrays(GL_TRIANGLE_FAN, 0, 4); sprintf(line, "opengl: fixed %06x", px(8, 8)); out(line);
  client_active(0x84C4); glDisableClientState(GL_TEXTURE_COORD_ARRAY); client_active(0x84C0); glDisableClientState(GL_COLOR_ARRAY);
  coordinates_of(0x84C4, 0, 0.8f); glColor3ub(0, 0, 0x33); attribute_pointer(3, 3, GL_FLOAT, 0, 0, own); attribute_on(3);
  glDrawArrays(GL_TRIANGLE_FAN, 0, 4); attribute_off(3); glDisableClientState(GL_TEXTURE_COORD_ARRAY); glDisableClientState(GL_VERTEX_ARRAY);
  sprintf(line, " %06x, at %d %d, errors %04x\n", px(8, 8), (int)attribute_location(fixes, "gl_Vertex"), (int)attribute_location(fixes, "place"), glGetError()); out(line);
  use_program(0); glColor4ub(255, 255, 255, 255); coordinates_of(0x84C4, 0, 0);

  // depth texture: 64x64, no pixels given. The nearer square stays; without it the farther one, drawn last, does
  GLuint deep[2]; GLint asked[3] = {0}; glGenTextures(2, deep);
  glBindTexture(GL_TEXTURE_2D, deep[0]); glTexImage2D(GL_TEXTURE_2D, 0, 0x1902, 64, 64, 0, 0x1902, GL_UNSIGNED_INT, 0); nearest();   // GL_DEPTH_COMPONENT
  bind_framebuffer(FRAMEBUFFER, framebuffer[0]); framebuffer_texture(FRAMEBUFFER, DEPTH, GL_TEXTURE_2D, deep[0], 0); complete = framebuffer_status(FRAMEBUFFER);
  glViewport(0, 0, 64, 64); glClearColor(1, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthFunc(0); GLenum no_function = glGetError(); glGetIntegerv(GL_DEPTH_FUNC, &asked[0]);
  use_program(flat); uniform4f(color, 0.2f, 0.2f, 0.2f, 0.5f); square(0, 0, 0.5f, 1, -0.5f); use_program(sides); square(0, 0, 1, 0.5f, 0.5f);
  sprintf(line, "opengl: depth texture %04x, %06x %06x %06x", complete, px(8, 8), px(56, 8), px(56, 56)); out(line);
  framebuffer_texture(FRAMEBUFFER, DEPTH, GL_TEXTURE_2D, 0, 0); square(0, 0, 1, 0.5f, 0.5f);
  glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &asked[1]); glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, 0x884A, &asked[2]);   // GL_TEXTURE_DEPTH_SIZE
  sprintf(line, ", off %06x, asked %04x (a wrong one %04x) %04x %d\n", px(8, 8), (unsigned)asked[0], no_function, (unsigned)asked[1], (int)asked[2]); out(line);
  // lod: 4x4 of 404040 with levels of 808080 under it, on one pixel (or 2x2 of a host that draws larger: a smaller level
  // either way); then that texture drawn into, with a depth texture of its size
  unsigned char dark[64], light[16]; GLuint levels; GLfloat most = 0; for (int i = 0; i < 64; i++) dark[i] = 0x40; for (int i = 0; i < 16; i++) light[i] = 0x80;
  glDisable(GL_DEPTH_TEST); use_program(0); bind_framebuffer(FRAMEBUFFER, 0); glViewport(0, 0, N, N); clear();
  glGenTextures(1, &levels); glBindTexture(GL_TEXTURE_2D, levels); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, dark);
  for (int i = 1; i < 3; i++) glTexImage2D(GL_TEXTURE_2D, i, GL_RGB8, 4 >> i, 4 >> i, 0, GL_RGBA, GL_UNSIGNED_BYTE, light);
  nearest(); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, 0x813A, 0); glTexParameteri(GL_TEXTURE_2D, 0x813C, 0); glTexParameteri(GL_TEXTURE_2D, 0x813D, 2);   // GL_TEXTURE_MIN_LOD, _BASE_LEVEL, _MAX_LEVEL
  glEnable(GL_TEXTURE_2D); quad(8, 8, 9, 9); glTexParameteri(GL_TEXTURE_2D, 0x813B, 0); quad(16, 8, 17, 9); glGetTexParameterfv(GL_TEXTURE_2D, 0x813B, &most); glDisable(GL_TEXTURE_2D);   // GL_TEXTURE_MAX_LOD
  sprintf(line, "opengl: lod %06x, at most %d %06x", px(8, 8), (int)most, px(16, 8)); out(line);
  glBindTexture(GL_TEXTURE_2D, deep[1]); glTexImage2D(GL_TEXTURE_2D, 0, 0x81A6, 4, 4, 0, 0x1902, GL_UNSIGNED_INT, 0);   // GL_DEPTH_COMPONENT24
  bind_framebuffer(FRAMEBUFFER, framebuffer[0]); framebuffer_texture(FRAMEBUFFER, COLOR, GL_TEXTURE_2D, levels, 0); framebuffer_texture(FRAMEBUFFER, DEPTH, GL_TEXTURE_2D, deep[1], 0);
  glViewport(0, 0, 4, 4); glClearColor(1, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); glEnable(GL_DEPTH_TEST); use_program(flat); square(0, 0, 0.5f, 1, -0.5f); use_program(sides); square(0, 0, 1, 1, 0.5f);
  glDisable(GL_DEPTH_TEST); glDepthFunc(GL_LESS); use_program(0); sprintf(line, ", drawn into %04x %06x %06x, errors %04x\n", framebuffer_status(FRAMEBUFFER), px(0, 0), px(3, 3), glGetError()); out(line);
  bind_framebuffer(FRAMEBUFFER, 0); glViewport(0, 0, N, N); clear(); glEnable(GL_TEXTURE_2D);

  // packed: 0xff336699 is alpha, red, green, blue from the top (GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV); 0x336699ff red,
  // green, blue, alpha (GL_RGBA, GL_UNSIGNED_INT_8_8_8_8)
  static const unsigned int high = 0xFF336699, low = 0x336699FF; GLuint two[2]; glGenTextures(2, two);
  glBindTexture(GL_TEXTURE_2D, two[0]); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, 0x80E1, 0x8367, &high); nearest(); quad(0, 32, 16, 48);
  glBindTexture(GL_TEXTURE_2D, two[1]); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, 0x8035, &low); nearest(); quad(16, 32, 32, 48);
  sprintf(line, "opengl: packed %06x %06x", px(8, 40), px(24, 40)); out(line);
  // as one 16-bit number, 336699 (alpha ff) in four bits each: 369f, bgra 963f, and turned f963. ff0000 with blue's top
  // bit, 5 bits each: 10000 is 84. 6 bits of green: 100000 is 82
  static const struct { unsigned short v; GLenum format, type; } six[6] = {{0x369F, GL_RGBA, 0x8033}, {0x963F, 0x80E1, 0x8033}, {0xF963, GL_RGBA, 0x8365},
    {0xF821, GL_RGBA, 0x8034}, {0xC01F, GL_RGBA, 0x8366}, {0xFC00, GL_RGB, 0x8363}};
  for (int i = 0; i < 6; i++) { glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, six[i].format, six[i].type, &six[i].v); quad(32, 32, 48, 48); sprintf(line, " %06x", px(40, 40)); out(line); }
  glDisable(GL_TEXTURE_2D);
  sprintf(line, ", errors %04x\n", glGetError()); out(line);

  // once: a function that adds 0.2 to a variable at each call, as the one argument of vec3(): 33 three times, not 336699.
  // begun: glBegin with a program, which reads each vertex's own colour and coordinates, not what comes after the last
  // (attribute 0 is the vertex: every other corner is given by that name).
  // compiled: a program is linked from the shader as it was compiled, not from a text given since
  GLuint single = program(vertex, "float n = 0.0; float next() { n += 0.2; return n; }\nvoid main() { gl_FragColor = vec4(vec3(next()), 1.0); }\n");
  use_program(single); uniform_matrix(uniform_location(single, "where"), 1, 0, same); square(0, 0, 1, 1, 0); sprintf(line, "opengl: once %06x", px(8, 8)); out(line);
  use_program(fixes); coordinates_of(0x84C4, 0, 0.4f); glColor3ub(0, 0, 0x99); glTexCoord2f(0.2f, 0);
  glBegin(GL_QUADS); for (int i = 0; i < 4; i++) if (i & 1) attribute2f(0, corners[2 * i], corners[2 * i + 1]); else glVertex2f(corners[2 * i], corners[2 * i + 1]); glColor3ub(0, 0, 0); glTexCoord2f(0.8f, 0); coordinates_of(0x84C4, 0, 0.8f); glEnd();
  sprintf(line, ", begun %06x", px(8, 8)); out(line); coordinates_of(0x84C4, 0, 0); glTexCoord2f(0, 0); glColor4ub(255, 255, 255, 255);
  static const char *const red = "void main() { gl_FragColor = vec4(1.0, 0.0, 0.0, 1.0); }\n", *const green = "void main() { gl_FragColor = vec4(0.0, 1.0, 0.0, 1.0); }\n", *const wrong = "void main() { gl_FragColor = nothing; }\n";
  GLuint again = create_program(), part = shader(0x8B30, red); GLint linked[2] = {0};
  attach_shader(again, shader(0x8B31, vertex)); attach_shader(again, part); bind_attribute(again, 3, "place"); shader_source(part, 1, &green, 0); link_program(again); get_program(again, 0x8B82, &linked[0]);
  use_program(again); uniform_matrix(uniform_location(again, "where"), 1, 0, same); square(0, 0, 1, 1, 0); sprintf(line, ", compiled %06x, errors %04x\n", px(8, 8), glGetError()); out(line);
  // values: a macro in its own argument is one step (0.2, not 0.4), a sum in parentheses is multiplied whole (0.4, not
  // 0.3) and taken away whole (0.6, not 1.2): 336699. named: the fragment shader's own constant has the varying's name.
  GLuint values = program(vertex, "float n = 0.1, up = 0.0;\n#define SAME(a) (a)\n#define up (up + 0.2)\nvoid main() { gl_FragColor = vec4(SAME(up), (n + n) * 2.0, 1.0 - (n + n + n + n), 1.0); }\n");
  GLuint named = program(vertex, "const vec3 at = vec3(0.2, 0.4, 0.6); void main() { gl_FragColor = vec4(at, 1.0); }\n");
  use_program(values); uniform_matrix(uniform_location(values, "where"), 1, 0, same); square(0, 0, 1, 1, 0); sprintf(line, "opengl: values %06x", px(8, 8)); out(line);
  use_program(named); uniform_matrix(uniform_location(named, "where"), 1, 0, same); square(0, 0, 1, 1, 0); sprintf(line, ", named %06x, errors %04x\n", px(8, 8), glGetError()); out(line);
  // left: a loop whose only end is discard, on the left half (336699 stays); beside it the greatest float and 1.0 (green)
  GLuint endless = program(vertex, "varying vec2 at; void main() { if (at.x < 0.5) for (;;) if (at.y < 2.0) discard; gl_FragColor = vec4(0.0, min(3.4028235e38, at.x + 1.0), 0.0, 1.0); }\n");
  use_program(endless); uniform_matrix(uniform_location(endless, "where"), 1, 0, same); square(0, 0, 1, 1, 0); sprintf(line, "opengl: left by discard %06x, beside %06x, errors %04x\n", px(8, 8), px(120, 8), glGetError()); out(line);
  // kept: the depth of what was drawn into a texture of one level is there when it has more: the farther square, green,
  // is seen beside the nearer one (a host that draws larger has a depth buffer of each size: it is red there)
  GLuint grown; glGenTextures(1, &grown); glBindTexture(GL_TEXTURE_2D, grown); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0); nearest();
  bind_framebuffer(FRAMEBUFFER, framebuffer[0]); framebuffer_texture(FRAMEBUFFER, COLOR, GL_TEXTURE_2D, grown, 0); framebuffer_texture(FRAMEBUFFER, DEPTH, GL_TEXTURE_2D, 0, 0); framebuffer_renderbuffer(FRAMEBUFFER, DEPTH, RENDERBUFFER, depth);
  glViewport(0, 0, 64, 64); glClearColor(1, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); glEnable(GL_DEPTH_TEST); use_program(flat); square(0, 0, 0.5f, 1, -0.5f);
  generate_mipmap(GL_TEXTURE_2D); use_program(sides); square(0, 0, 1, 1, 0.5f); glDisable(GL_DEPTH_TEST);
  sprintf(line, "opengl: kept with levels %06x %06x, errors %04x\n", px(8, 8), px(56, 8), glGetError()); out(line);
  use_program(again); bind_framebuffer(FRAMEBUFFER, 0); glViewport(0, 0, N, N);
  if (mistake) {
    // the program in use goes on when a link of it fails, and cannot be taken again; the other attachment point keeps
    // what is not done when the first is given a texture
    GLenum error, status[3];
    shader_source(part, 1, &wrong, 0); compile_shader(part); link_program(again); get_program(again, 0x8B82, &linked[1]); while (glGetError()) {} square(0, 0, 1, 1, 0); error = glGetError(); use_program(again);
    sprintf(line, "opengl: a link's mistake: %d then %d, a draw %04x, taken again %04x\n", (int)linked[0], (int)linked[1], error, glGetError()); out(line);
    bind_framebuffer(FRAMEBUFFER, framebuffer[1]); framebuffer_renderbuffer(FRAMEBUFFER, DEPTH, RENDERBUFFER, 0); framebuffer_texture(FRAMEBUFFER, COLOR + 1, GL_TEXTURE_2D, plain, 0); status[0] = framebuffer_status(FRAMEBUFFER);
    framebuffer_texture(FRAMEBUFFER, COLOR, GL_TEXTURE_2D, plain, 0); status[1] = framebuffer_status(FRAMEBUFFER); framebuffer_texture(FRAMEBUFFER, COLOR + 1, GL_TEXTURE_2D, 0, 0); status[2] = framebuffer_status(FRAMEBUFFER);
    sprintf(line, "opengl: a second colour: %04x %04x, off %04x\n", status[0], status[1], status[2]); out(line);
  }
  // mirrored: red and green, read at 1.75 (0.25, the other way round) and at 1.25 (0.75)
  static const unsigned char pair[8] = {255, 0, 0, 255, 0, 255, 0, 255}; GLuint more[2]; glGenTextures(2, more);
  use_program(0); clear(); glColor4ub(255, 255, 255, 255); glEnable(GL_TEXTURE_2D);
  glBindTexture(GL_TEXTURE_2D, more[0]); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 2, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, pair); nearest(); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, 0x8370);   // GL_MIRRORED_REPEAT
  for (int i = 0; i < 2; i++) { glBegin(GL_QUADS); for (int k = 0; k < 4; k++) { glTexCoord2f(i ? 1.25f : 1.75f, 0.5f); glVertex2f((float)(16 * i + (k == 1 || k == 2 ? 16 : 0)), k < 2 ? 0 : 16); } glEnd(); }
  sprintf(line, "opengl: mirrored %06x %06x, errors %04x\n", px(8, 8), px(24, 8), glGetError()); out(line);
  // pixel buffers: 336699 and 66cc33 from the fifth byte of one; the first of them again over the second; one texel too
  // many for it, and one from it while it is mapped (each is GL_INVALID_OPERATION and changes nothing); a pixel read into it
  static const unsigned char bytes[12] = {0, 0, 0, 0, 0x33, 0x66, 0x99, 255, 0x66, 0xCC, 0x33, 255}; unsigned char back[4] = {0}; GLuint buffer; GLint told = 0; GLenum wrongs[2]; unsigned was[4];
  void (APIENTRY *gen_buffers)(GLsizei, GLuint *) = ext("glGenBuffers"), (APIENTRY *bind_buffer)(GLenum, GLuint) = ext("glBindBuffer"), (APIENTRY *buffer_data)(GLenum, int, const void *, GLenum) = ext("glBufferData");
  void (APIENTRY *buffer_back)(GLenum, int, int, void *) = ext("glGetBufferSubData"), *(APIENTRY *map_buffer)(GLenum, GLenum) = ext("glMapBuffer"); GLboolean (APIENTRY *unmap_buffer)(GLenum) = ext("glUnmapBuffer");
  gen_buffers(1, &buffer); bind_buffer(0x88EC, buffer); buffer_data(0x88EC, 12, bytes, 0x88E4); glGetIntegerv(0x88EF, &told);   // GL_PIXEL_UNPACK_BUFFER, GL_STATIC_DRAW, GL_PIXEL_UNPACK_BUFFER_BINDING
  glBindTexture(GL_TEXTURE_2D, more[1]); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 2, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, (void *)4); nearest(); quad(0, 0, 32, 16); was[0] = px(8, 8); was[1] = px(24, 8);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 1, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, (void *)4); quad(0, 0, 32, 16); was[2] = px(8, 8); was[3] = px(24, 8);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 2, 1, GL_RGBA, GL_UNSIGNED_BYTE, (void *)8); wrongs[0] = glGetError();
  map_buffer(0x88EC, 0x88BA); glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, (void *)8); wrongs[1] = glGetError(); unmap_buffer(0x88EC); bind_buffer(0x88EC, 0);
  quad(0, 0, 32, 16); bind_buffer(0x88EB, buffer); glReadPixels(8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, (void *)8); buffer_back(0x88EB, 8, 4, back); bind_buffer(0x88EB, 0); glDisable(GL_TEXTURE_2D);   // GL_PIXEL_PACK_BUFFER
  sprintf(line, "opengl: pixel buffers %06x %06x, a part %06x %06x, bound %d, wrong ones %04x %04x, read back %02x%02x%02x%02x, errors %04x\n", was[0], was[1], was[2], was[3], told == (GLint)buffer, wrongs[0], wrongs[1], back[0], back[1], back[2], back[3], glGetError()); out(line);
  // one of two: a framebuffer object with a depth buffer only (a stencil test nothing would pass: 336699 is drawn), then
  // with a stencil buffer only (a depth test nothing would pass: green is drawn), whose stencil test counts: 1 is there
  // after its clear, so where 2 is asked for nothing is drawn
  bind_framebuffer(FRAMEBUFFER, framebuffer[0]); glViewport(0, 0, 64, 64); glClearColor(1, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  glEnable(GL_STENCIL_TEST); glStencilFunc(GL_NEVER, 1, 255); use_program(flat); square(0, 0, 0.5f, 1, 0); was[0] = px(8, 8);
  framebuffer_renderbuffer(FRAMEBUFFER, DEPTH, RENDERBUFFER, 0); framebuffer_renderbuffer(FRAMEBUFFER, 0x8D20, RENDERBUFFER, depth); GLenum only = framebuffer_status(FRAMEBUFFER);   // GL_STENCIL_ATTACHMENT_EXT
  glClearStencil(1); glClear(GL_STENCIL_BUFFER_BIT); glClearStencil(0); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_NEVER);
  glStencilFunc(GL_EQUAL, 1, 255); use_program(sides); square(0, 0, 0.5f, 1, 0); was[1] = px(8, 8); glStencilFunc(GL_EQUAL, 2, 255); use_program(flat); square(0, 0, 0.5f, 1, 0); was[2] = px(8, 8);
  glDepthFunc(GL_LESS); glDisable(GL_DEPTH_TEST); glStencilFunc(GL_ALWAYS, 0, 255); glDisable(GL_STENCIL_TEST); framebuffer_renderbuffer(FRAMEBUFFER, 0x8D20, RENDERBUFFER, 0);
  bind_framebuffer(FRAMEBUFFER, 0); glViewport(0, 0, N, N); sprintf(line, "opengl: one of two %06x, %04x %06x %06x, errors %04x\n", was[0], only, was[1], was[2], glGetError()); out(line);
  // reference: the alpha test compares bytes. 0.5 is 128 (127.5, to the even number): an alpha of 128 is equal to it,
  // without a program and with one; then each alpha of 256 beside a reference of the same number, a pixel each
  static unsigned char cells[16 * 16 * 4]; int equal = 0;
  clear(); glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_EQUAL, 0.5f); use_program(0); glColor4ub(255, 255, 255, 128); quad(0, 0, 16, 16); glColor4ub(255, 255, 255, 255);
  use_program(flat); uniform4f(uniform_location(flat, "color[2]"), 0, 0, 0, 0); uniform4f(color, 1, 1, 1, 128 / 255.0f); square(0.25f, 0, 0.5f, 0.25f, 0); was[0] = px(8, 8); was[1] = px(40, 8);
  clear(); for (int k = 0; k < 256; k++) { float x = (float)(k % 16) / N, y = (float)(k / 16) / N; glAlphaFunc(GL_EQUAL, (float)k / 255.0f); uniform4f(color, 1, 1, 1, (float)k / 255.0f); square(x, y, x + 1.0f / N, y + 1.0f / N, 0); }
  glDisable(GL_ALPHA_TEST); glAlphaFunc(GL_ALWAYS, 0); use_program(0); glReadPixels(0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, cells); for (int k = 0; k < 256; k++) equal += cells[4 * k] == 255;
  sprintf(line, "opengl: reference %06x %06x, equal %d of 256, errors %04x\n", was[0], was[1], equal, glGetError()); out(line);
  // counts: one below 0 is GL_INVALID_VALUE, and nothing is written, deleted or drawn
  static const char *const names[] = {"glGenTextures", "glDeleteTextures", "glGenBuffers", "glDeleteBuffers", "glGenProgramsARB", "glDeleteProgramsARB", "glGenQueries", "glDeleteQueries",
    "glGenFramebuffersEXT", "glDeleteFramebuffersEXT", "glGenRenderbuffersEXT", "glDeleteRenderbuffersEXT"};
  enum { NAMES = sizeof names / sizeof names[0] }; GLuint untouched = 77; int refused = 0;
  for (int i = 0; i < NAMES; i++) { void (APIENTRY *f)(GLsizei, GLuint *) = i == 0 ? glGenTextures : i == 1 ? (void (APIENTRY *)(GLsizei, GLuint *))glDeleteTextures : (void (APIENTRY *)(GLsizei, GLuint *))ext(names[i]); f(-1, &untouched); refused += glGetError() == GL_INVALID_VALUE; }
  void (APIENTRY *many)(GLenum, const GLint *, const GLsizei *, GLsizei) = ext("glMultiDrawArrays"), (APIENTRY *many_elements)(GLenum, const GLsizei *, GLenum, const void *const *, GLsizei) = ext("glMultiDrawElements");
  many(GL_TRIANGLES, 0, 0, -1); refused += glGetError() == GL_INVALID_VALUE; many_elements(GL_TRIANGLES, 0, GL_UNSIGNED_SHORT, 0, -1); refused += glGetError() == GL_INVALID_VALUE;
  glDrawArrays(GL_TRIANGLES, 0, -1); refused += glGetError() == GL_INVALID_VALUE; glDrawElements(GL_TRIANGLES, -1, GL_UNSIGNED_SHORT, 0); refused += glGetError() == GL_INVALID_VALUE;
  shader_source(part, -1, &green, 0); refused += glGetError() == GL_INVALID_VALUE;
  sprintf(line, "opengl: counts below 0, refused %d of %d, %u\n", refused, NAMES + 5, untouched); out(line);
  // deleted: what is deleted leaves the framebuffer object bound: the depth buffer, then the only colour
  void (APIENTRY *delete_renderbuffers)(GLsizei, const GLuint *) = ext("glDeleteRenderbuffersEXT"); GLenum left[3];
  use_program(0); bind_framebuffer(FRAMEBUFFER, framebuffer[1]); framebuffer_texture(FRAMEBUFFER, COLOR, GL_TEXTURE_2D, plain, 0); framebuffer_renderbuffer(FRAMEBUFFER, DEPTH, RENDERBUFFER, depth);
  left[0] = framebuffer_status(FRAMEBUFFER); delete_renderbuffers(1, &depth); left[1] = framebuffer_status(FRAMEBUFFER); glDeleteTextures(1, &plain); left[2] = framebuffer_status(FRAMEBUFFER);
  bind_framebuffer(FRAMEBUFFER, 0); sprintf(line, "opengl: deleted %04x %04x %04x, errors %04x\n", left[0], left[1], left[2], glGetError()); out(line);
}
