// SPDX-License-Identifier: GPL-2.0-or-later
// A .NET Framework 4 program for base/dotnet (docs/dotnet.md): what tests/dotnet.sh runs. Each part prints a line, "ok"
// or what was wrong; then a window of SDL2's with a picture by OpenGL: a texture, a program, a framebuffer object.
using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Xml.Linq;

static class Hello {
  static int wrong;
  static void Check(string what, object got, object want) { bool ok = Equals(got, want); if (!ok) wrong++; Console.WriteLine(what + ": " + (ok ? "ok" : "got " + got + ", not " + want)); }
  static string Hex(byte[] b) { return string.Concat(b.Select(x => x.ToString("x2"))); }

  static void Files() {
    Directory.SetCurrentDirectory(Path.GetDirectoryName(typeof(Hello).Assembly.Location));
    Check("a file of the app's", File.ReadAllText("data/words.txt").Trim(), "one two three");
    string said; using (var f = File.Open("data/words.txt", FileMode.Open)) Check("opened to write too, and only read", f.ReadByte(), (int)'o');   // (tests/dotnet.sh: it is not among what is kept)
    Directory.CreateDirectory("kept/deep"); File.WriteAllText("kept/deep/a.txt", "first"); File.AppendAllText("kept/deep/a.txt", ", second");
    using (var f = File.Open("kept/deep/a.txt", FileMode.Open)) { f.Seek(2, SeekOrigin.Begin); f.WriteByte((byte)'R'); }
    Check("written, added to, changed", File.ReadAllText("kept/deep/a.txt"), "fiRst, second");
    File.Copy("kept/deep/a.txt", "kept/b.txt"); File.Move("kept/b.txt", "kept/c.txt"); File.WriteAllText("kept/gone.txt", ""); File.Delete("kept/gone.txt");
    Check("listed", string.Join(" ", new DirectoryInfo("kept").GetFileSystemInfos().Select(i => i.Name).OrderBy(n => n)), "c.txt deep");
    File.WriteAllText("kept/x", "new"); said = ""; try { File.Move("kept/x", "kept/c.txt"); } catch (IOException) { said = "there is one"; } Check("moved onto another", said + " " + File.ReadAllText("kept/c.txt"), "there is one fiRst, second");
    File.WriteAllText("kept/y", "old"); File.Replace("kept/x", "kept/y", "kept/z"); Check("replaced, the old one kept", File.ReadAllText("kept/y") + " " + File.ReadAllText("kept/z") + " " + File.Exists("kept/x"), "new old False");
    said = ""; try { File.Copy("kept/y", "kept/y", true); } catch (IOException) { said = "in use"; } Check("copied onto itself", said + " " + File.ReadAllText("kept/y"), "in use new"); File.Delete("kept/y"); File.Delete("kept/z");
    Check("its size", new FileInfo("kept/c.txt").Length, 13L);
    said = ""; try { File.ReadAllText("kept/none.txt"); } catch (FileNotFoundException) { said = "not found"; } Check("a file that is not there", said, "not found");
    Check("XML", XDocument.Parse("<a><b n='4'/></a>").Root.Element("b").Attribute("n").Value, "4");
  }
  static void Hashes() {
    byte[] abc = Encoding.ASCII.GetBytes("abc"), many = Enumerable.Repeat((byte)'a', 1000000).ToArray(), key = Encoding.ASCII.GetBytes("Jefe"), what = Encoding.ASCII.GetBytes("what do ya want for nothing?");
    using (var h = MD5.Create()) { Check("MD5", Hex(h.ComputeHash(abc)), "900150983cd24fb0d6963f7d28e17f72"); Check("MD5 of a million", Hex(h.ComputeHash(many)), "7707d6ae4e027c70eea2a935c2296f21"); }   // (RFC 1321, FIPS 180's)
    using (var h = SHA1.Create()) Check("SHA-1", Hex(h.ComputeHash(abc)), "a9993e364706816aba3e25717850c26c9cd0d89d");
    using (var h = SHA256.Create()) Check("SHA-256", Hex(h.ComputeHash(abc)), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    using (var h = new HMACMD5(key)) Check("HMAC-MD5", Hex(h.ComputeHash(what)), "750c783e6ab0b503eaa86e310a5db738");   // (RFC 2202, 4231)
    using (var h = new HMACSHA256(key)) Check("HMAC-SHA-256", Hex(h.ComputeHash(what)), "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
  }
  static void Calls() {
    int sum = 0; Func<int, string, int> add = (n, s) => sum += n + s.Length;
    IAsyncResult r = add.BeginInvoke(4, "abc", null, null); Check("BeginInvoke", r.AsyncWaitHandle.WaitOne(1000) && r.IsCompleted, true); Check("what it did", sum, 7);
    for (int i = 0; i < 20000; i++) GC.KeepAlive(new byte[1024]); GC.Collect();   // (what BeginInvoke gives back is an object like others: the collector moves it)
    r = add.BeginInvoke(1, "", null, null); Check("BeginInvoke after a collection", r.IsCompleted && r.GetType().IsClass, true);
    Action fails = () => { throw new InvalidOperationException("on purpose"); }; fails.BeginInvoke(null, null);
    var w = Stopwatch.StartNew(); Thread.Sleep(30); Check("Sleep(30)", w.ElapsedMilliseconds >= 29 && w.ElapsedMilliseconds < 1000, true);
    Check("a number", 1234.5.ToString("N2", CultureInfo.InvariantCulture), "1,234.50"); Check("ModF", Math.Round(-2.5) + Math.Truncate(3.7), 1.0);
  }

  const string SDL = "SDL2.dll", GL = "opengl32.dll";
  [DllImport(SDL, CallingConvention = CallingConvention.Cdecl)] static extern int SDL_Init(uint flags);
  [DllImport(SDL, CallingConvention = CallingConvention.Cdecl)] static extern IntPtr SDL_CreateWindow(byte[] title, int x, int y, int w, int h, uint flags);
  [DllImport(SDL, CallingConvention = CallingConvention.Cdecl)] static extern IntPtr SDL_GL_CreateContext(IntPtr window);
  [DllImport(SDL, CallingConvention = CallingConvention.Cdecl)] static extern void SDL_GL_SwapWindow(IntPtr window);
  [DllImport(SDL, CallingConvention = CallingConvention.Cdecl)] static extern int SDL_GL_SetSwapInterval(int interval);
  [DllImport(SDL, CallingConvention = CallingConvention.Cdecl)] static extern int SDL_ShowCursor(int show);
  [DllImport(GL)] static extern void glClearColor(float r, float g, float b, float a);
  [DllImport(GL)] static extern void glClear(uint mask);
  [DllImport(GL)] static extern void glEnable(uint cap);
  [DllImport(GL)] static extern void glBlendFunc(uint src, uint dst);
  [DllImport(GL)] static extern void glViewport(int x, int y, int w, int h);
  [DllImport(GL)] static extern void glMatrixMode(uint mode);
  [DllImport(GL)] static extern void glLoadIdentity();
  [DllImport(GL)] static extern void glOrtho(double l, double r, double b, double t, double n, double f);
  [DllImport(GL)] static extern void glGenTextures(int n, out uint name);
  [DllImport(GL)] static extern void glBindTexture(uint target, uint name);
  [DllImport(GL)] static extern void glTexParameteri(uint target, uint name, int v);
  [DllImport(GL)] static extern void glTexImage2D(uint target, int level, int inner, int w, int h, int border, uint format, uint type, byte[] p);
  [DllImport(GL)] static extern void glGenFramebuffers(int n, out uint name);
  [DllImport(GL)] static extern void glBindFramebuffer(uint target, uint name);
  [DllImport(GL)] static extern void glFramebufferTexture2D(uint target, uint at, uint kind, uint texture, int level);
  [DllImport(GL)] static extern uint glCheckFramebufferStatus(uint target);
  [DllImport(GL)] static extern uint glCreateShader(uint type);
  [DllImport(GL)] static extern void glShaderSource(uint shader, int n, string[] text, int[] length);
  [DllImport(GL)] static extern void glCompileShader(uint shader);
  [DllImport(GL)] static extern void glGetShaderiv(uint shader, uint what, out int v);
  [DllImport(GL)] static extern uint glCreateProgram();
  [DllImport(GL)] static extern void glAttachShader(uint program, uint shader);
  [DllImport(GL)] static extern void glDeleteShader(uint shader);
  [DllImport(GL)] static extern void glLinkProgram(uint program);
  [DllImport(GL)] static extern void glUseProgram(uint program);
  [DllImport(GL)] static extern int glGetUniformLocation(uint program, string name);
  [DllImport(GL)] static extern void glUniform3fv(int at, int n, float[] v);
  [DllImport(GL)] static extern void glEnableClientState(uint what);
  [DllImport(GL)] static extern unsafe void glVertexPointer(int size, uint type, int stride, float* p);
  [DllImport(GL)] static extern unsafe void glColorPointer(int size, uint type, int stride, float* p);
  [DllImport(GL)] static extern unsafe void glTexCoordPointer(int size, uint type, int stride, float* p);
  [DllImport(GL)] static extern void glDrawArrays(uint mode, int first, int n);
  [DllImport(GL)] static extern uint glGetError();

  static uint Texture(int w, int h, byte[] rgba) {
    uint t; glGenTextures(1, out t); glBindTexture(0xDE1, t); glTexParameteri(0xDE1, 0x2800, 0x2600); glTexParameteri(0xDE1, 0x2801, 0x2600);
    glTexImage2D(0xDE1, 0, 0x1908, w, h, 0, 0x1908, 0x1401, rgba); return t;
  }
  static unsafe void Quad(float x, float y, float w, float h, float r, float g, float b, float a) {
    float[] v = { x, y, r, g, b, a, 0, 0, x, y + h, r, g, b, a, 0, 1, x + w, y + h, r, g, b, a, 1, 1, x + w, y, r, g, b, a, 1, 0 };
    fixed (float* p = v) { glVertexPointer(2, 0x1406, 32, p); glColorPointer(4, 0x1406, 32, p + 2); glTexCoordPointer(2, 0x1406, 32, p + 6); glDrawArrays(7, 0, 4); }
  }
  static void Space(int w, int h, bool down) { glViewport(0, 0, w, h); glMatrixMode(0x1701); glLoadIdentity(); if (down) glOrtho(0, w, h, 0, -1, 1); else glOrtho(0, w, 0, h, -1, 1); glMatrixMode(0x1700); glLoadIdentity(); }
  static uint Shader(uint type, string text) { uint s = glCreateShader(type); int ok; glShaderSource(s, 1, new[] { text }, new[] { text.Length }); glCompileShader(s); glGetShaderiv(s, 0x8B81, out ok); Check("a shader", ok, 1); return s; }

  static void Picture() {
    Check("SDL_Init", SDL_Init(0x20), 0); IntPtr window = SDL_CreateWindow(Encoding.ASCII.GetBytes("hello\0"), 0, 0, 320, 240, 2); SDL_GL_CreateContext(window); SDL_ShowCursor(0);
    foreach (uint a in new uint[] { 0x8074, 0x8076, 0x8078 }) glEnableClientState(a);
    glEnable(0xDE1); glEnable(0xBE2); glBlendFunc(0x302, 0x303);
    // red, green / blue, half-clear white: the first row is the one a texture coordinate of 0 reads
    uint four = Texture(2, 2, new byte[] { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 128 }), small = Texture(32, 32, null), fbo;
    glGenFramebuffers(1, out fbo); glBindFramebuffer(0x8D40, fbo); glFramebufferTexture2D(0x8D40, 0x8CE0, 0xDE1, small, 0); Check("a framebuffer", glCheckFramebufferStatus(0x8D40), 0x8CD5u);
    // a texture with a picture in it is a framebuffer's too, and keeps it; also when it is given another one
    uint seen = Texture(2, 2, new byte[16]), other; glGenFramebuffers(1, out other); glBindFramebuffer(0x8D40, other); glFramebufferTexture2D(0x8D40, 0x8CE0, 0xDE1, seen, 0);
    glTexImage2D(0xDE1, 0, 0x1908, 2, 2, 0, 0x1908, 0x1401, new byte[] { 0, 255, 255, 255, 255, 0, 255, 255, 255, 255, 0, 255, 0, 0, 0, 255 }); uint held = Texture(1, 1, new byte[] { 255, 128, 0, 255 });
    glFramebufferTexture2D(0x8D40, 0x8CE0, 0xDE1, held, 0);
    uint program = glCreateProgram();
    uint vertex = Shader(0x8B31, "varying vec2 at; varying vec4 color;\nvoid main() { at = gl_MultiTexCoord0.xy; color = gl_Color; gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex; }");
    uint fragment = Shader(0x8B30, "uniform sampler2D tex; uniform vec3 tint; varying vec2 at; varying vec4 color; vec4 px;\n#define HALF 0.5\nvoid darker(float by) { px.rgb *= by; }\n" +
      "void main() { px = texture2D(tex, at); if (at.x > HALF) { px.rgb = px.gbr; } darker(HALF * 2.0); gl_FragColor = vec4(px.rgb * tint, px.a) * color; }");
    glAttachShader(program, vertex); glAttachShader(program, fragment); glDeleteShader(vertex); glDeleteShader(fragment);   // (they live as long as the program)
    glLinkProgram(program); int tint = glGetUniformLocation(program, "tint"); Check("a uniform", tint >= 0 && glGetUniformLocation(program, "none") == -1, true);
    for (int frame = 0; frame < 30; frame++) {
      // into the texture, whose row 0 is at the bottom: its lower half yellow
      glBindFramebuffer(0x8D40, fbo); Space(32, 32, false); glClearColor(0, 0.25f, 0.5f, 1); glClear(0x4000); glBindTexture(0xDE1, four); glUseProgram(0); Quad(8, 0, 16, 16, 1, 1, 1, 1);
      glBindFramebuffer(0x8D40, 0); Space(320, 240, true); glClearColor(0.125f, 0.125f, 0.125f, 1); glClear(0x4000);
      Quad(16, 16, 96, 96, 1, 1, 1, 1);                                                    // the four texels, upright
      glUseProgram(program); glUniform3fv(tint, 1, new[] { 1f, 0.5f, 1f }); Quad(128, 16, 96, 96, 1, 1, 1, 1);
      glUseProgram(0); glBindTexture(0xDE1, small); Quad(16, 128, 96, 96, 1, 1, 1, 1);     // what was drawn, its row 0 at the top here
      Quad(128, 128, 96, 96, 1, 1, 1, 0.5f);
      glBindTexture(0xDE1, seen); Quad(240, 16, 64, 64, 1, 1, 1, 1); glBindTexture(0xDE1, held); Quad(240, 96, 64, 64, 1, 1, 1, 1); SDL_GL_SwapWindow(window);
    }
    Check("glGetError", glGetError(), 0u);
  }
  // `paced` as an argument (tests/dotnet.sh, on a display that counts its refreshes): what 120 frames take at a swap interval of 1, 30 at 4
  static void Paced() {
    SDL_Init(0x20); IntPtr window = SDL_CreateWindow(Encoding.ASCII.GetBytes("hello\0"), 0, 0, 320, 240, 2); SDL_GL_CreateContext(window); var w = new Stopwatch();
    foreach (int every in new[] { 1, 4 }) { SDL_GL_SetSwapInterval(every); for (int i = 0; i <= 120 / every; i++) { glClear(0x4000); SDL_GL_SwapWindow(window); if (i == 0) w.Restart(); } Console.WriteLine("paced: interval " + every + " " + w.ElapsedMilliseconds + " ms"); }
  }
  static int Main(string[] args) {
    if (args.Length == 1 && args[0] == "paced") { Paced(); Environment.Exit(0); }
    Console.WriteLine("hello " + string.Join(" ", args)); Files(); Hashes(); Calls(); Picture();
    Console.WriteLine(wrong == 0 ? "all ok" : wrong + " wrong");
    var open = File.Create("kept/open.txt"); open.Write(Encoding.ASCII.GetBytes("open"), 0, 4); open.Flush();   // (never closed: kept all the same)
    Environment.Exit(wrong == 0 ? 7 : 1); return 0;
  }
}
