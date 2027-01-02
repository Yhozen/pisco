# Shaders

What a Direct3D shader of shader model 4.0 to 5.0 (a DXBC container with an `SHDR` or `SHEX` part) becomes in WGSL,
and what that WGSL promises. A builder translates the shaders an app ships ([recipe.md](recipe.md#shaders)); a host
translates the ones the app makes at run time from the bytes a pipeline state record carries
([host.md](host.md#rings)); both must give the same translation. `pisco`'s translator is `web/gpu/dxbc2wgsl.js`, the
same file in the builder, the page and Node. DXIL and SPIR-V are translated by other tools (recipe.md) and are not
this page's.

## The module

- One entry point, `main`, of the shader's stage (vertex, fragment or compute). Hull and domain shaders are not
  translated: WebGPU has no such stages. A geometry shader is only translated with the vertex shader it is drawn with,
  in one of three ways: [of points](#a-geometry-shader-of-points), one that
  [passes a triangle on](#a-geometry-shader-that-passes-a-triangle-on), and any other that
  [makes triangles](#a-geometry-shader-that-makes-triangles).
- Bindings by register: constant buffer `cb<n>` at `@group(0) @binding(n)`, shader resource `t<n>` at group 1,
  sampler `s<n>` at group 2, unordered access view `u<n>` at group 3.
- Buffers are storage buffers. A shader with more than 10 of them (what Chrome offers a stage on Metal) reads some
  through a texture: structured ones that are only read and whose size is not asked for, those of the largest elements
  first, as many as are over. The WGSL then says `var t<n>: texture_2d<u32>`, and the resource in the JSON has
  `inTexture`. The host binds a texture of `rgba32uint` with a copy of the view in it, 4,096 texels (65,536 bytes) a
  row, zeros after the view's end, made again when the view's bytes changed. An element past the view's end gives
  zeros. A translation made before 2026-12-24 says `var<uniform> t<n>: array<vec4<u32>, 4096>` instead, and the host
  binds the copy as a uniform buffer: a view of more than 65,536 bytes is then not drawn with, and the log and the
  statistics say its size.
- A vertex shader's inputs are at their register as `@location`. A vertex shader's outputs and a pixel shader's
  inputs are at their register too, one `vec4` each: `f32`, or `u32` or `i32` and `@interpolate(flat)` when an
  element of the register is an integer.
- A translation is named by its shader only, so an image keeps the WGSL of the translator that built it until it is
  built again. A host that has a DXBC shader's bytes may translate them itself although the image has a translation,
  and the page does. The WGSL and the JSON it uses for a shader must fit each other: two translators may give a
  resource another binding. So WGSL of the image goes with a JSON of the host's own only where the image's JSON is the
  same.
- Its JSON (`<digest>.json`) has `stage`, `resources` (each one's `kind`, `space`, `register`, `count`,
  `resourceKind`, `group`, `binding`; a storage texture's also `format`, below; a typed buffer's also `texel`, `texelClass`, `texelDefault`, `written` and `place`, below; that of a buffer, or of a texture with atomics, which the shader both writes and loads from also `loads`, [below](#a-buffer-a-draws-shader-writes)), `inputs`, `outputs` (a vertex shader's; a pixel shader's are the targets it
  writes, each its `location`: a target it has none for is not written), a pixel shader's `varyings` (with their
  `interpolation`), a compute shader's `workgroup`, `clipDistances` (below), a vertex shader's `layer` ([below](#a-layer-of-the-target)), a pair's `points` or `primitives` ([below](#a-geometry-shader-of-points)), a pixel shader's `once` ([below](#a-draw-without-a-target)) and `notes`: what was approximated, in
  words.

## A compute shader's thread group

Direct3D 11 allows a group of 1,024 threads (1024 x 1024 x 64 at most) and 32 KiB of memory for the group. WebGPU's
defaults are 256 threads (256 x 256 x 64) and 16 KiB. A host asks its device for Direct3D's
(`maxComputeWorkgroupSizeX`, `Y` and `Z`, `maxComputeInvocationsPerWorkgroup`, `maxComputeWorkgroupStorageSize`:
`web/gpu/compute-limits.js`), or for what the adapter has where that is less. A shader over the device's limits does
not run: the log names the shader, the limit and what it needs.

## A table of constants

A shader's immediate constant buffer (`dcl_immediateConstantBuffer`, up to 4,096 rows) is a `const` of the module,
`icb`, read through a function, `_icb(<row>)`.

- **Never a private variable.** Tint makes one of those a local array of the entry point in Metal's language, filled
  for each pixel, and as a `const` it is one `constant` of the module. Measured on 2026-12-22 in Chrome 159 on an M1,
  1280x720 filled 4 times by a shader that reads a table of 256 rows twice: 32.9 ms as a private variable, 0.05 ms as
  a constant. In SPIR-V Tint writes both as one private variable of the module, and SwiftShader takes the same time
  for both. What it writes for Direct3D 12 was not looked at.
- **Read through a function**, because WGSL evaluates an element of a `const` at a constant row while the shader is
  made, and what is worked out from it: a row that is a NaN or an infinity as a float would refuse the shader. A
  function's argument is known only when it runs.
- **A row past the end gives zeros**, as in any constant buffer (the Direct3D 11.3 functional specification, 7.5 and
  7.5.1).
- **An array that holds constants is one too** (`dcl_indexableTemp`, `x0[96]`): every value a constant, written
  outside control flow and before the array is read. It is a `const` named after it (`x0`), read through `_x0(<row>)`, and
  the instructions that fill it are left out; an element nothing writes reads 0. Any other array stays a variable of
  the function. Measured on 2026-12-24 in Chrome on an M1, in Gothic 1 Remake: a blur with two arrays of 96 weights and
  one of 6, drawn over 1024x1024 texels: 165 to 360 ms a pass as variables, 0.7 to 2.4 ms as constants, five
  passes a frame.
- **A table of more than 2,047 rows** is constants of 1,024 rows, `icb0`, `icb1` and on: an array's constructor may
  have 2,047 elements in WGSL, and Tint refuses to read a constant of more than 32,768 bytes. (It refuses a private
  variable of that size too, so Chrome did not take these shaders before.)

A Vulkan shader's table is the same thing said another way. SPIR-V cannot index a constant by a value, so a compiler
copies the array to a variable of the function before each read, and naga writes that copy. `web/gpu/spirv-prep.js`
makes it a `const` of the module, `pisco_table_<n>`, and drops the copies.

- **What is a table**: a variable of a function or of the module that is only ever given one constant array, and of
  which only elements are read. Any other stays as it is.
- **Read without a function**, unlike `icb`: naga writes each read as a `let` of its own, and what a `let` holds is
  known only when the shader runs, so nothing is worked out from a row while the shader is made. A table with a read
  that stands in an expression stays a variable.
- **Measured** on 2026-12-22 in Chrome 159 on an M1, 1280x720 filled 4 times, a table of 256 rows read twice: 424 ms
  before, 0.07 ms after, the same picture. On SwiftShader 45 and 11 ms.
- **A row past the end** is undefined in SPIR-V (`OpAccessChain`: "behavior is undefined if not in bounds"), and
  Vulkan's robust access is about buffers and images, not constants. Here a changing row reads some row of the table
  (WGSL keeps an index inside an array), and a constant one the last row: naga refuses the whole shader for a constant
  row past the end, also where it is never reached. No shader may count on either.
- **A table of more than 2,047 rows or 32,768 bytes** is constants of up to 1,024 rows, as above, read through a
  function, `pisco_table_<n>_at(<row>)`; a row past its end is zeros. (Chrome refused a shader with a local array of more than
  32,768 bytes, so it did not take these before.)

## What is changed in a SPIR-V module

`web/gpu/spirv-prep.js` changes what naga or Chrome refuses and Vulkan allows; its head has the list. Of these:

- **A logical and or or of vectors** is a select: `a && b` is `select(a, b, a)`, `a || b` is `select(b, a, a)`, by
  component. Both sides are values already, so nothing is worked out that was not.
- **The sign of an operation.** SPIR-V has it in the operation, naga takes it from the type. So the operands and the result of a signed
  one on unsigned numbers are bit casts to and from the signed type: conversions, minimum, maximum, clamp, absolute value, sign, the
  highest bit, a field of bits, and a shift to the right, that one in both ways round. Atomics are left as they are.
- **A derivative where the pixels of a quad may part** (a `textureSample` inside an `if`) is undefined in Vulkan and an
  error in WGSL. A pixel shader that takes one says `diagnostic(off, derivative_uniformity)`, as a DXBC one does.

## Inputs and outputs addressed by a register

A range of inputs or outputs that an instruction indexes with a register (`dcl_indexRange`, as in `v[r0.x + 1]`) is
an array of `vec4<u32>` in the WGSL (`vreg`, `oreg`), filled from the stage's inputs and copied to its outputs. Each
register keeps its own `@location`, so the other stage links as it would without the range.

## The rows of a constant buffer

A shader declares how many rows of 16 bytes each constant buffer has (`dcl_constantbuffer cb1[13]`), and whether it reads
one at a row that it works out (`dynamicIndexed`).

- **Direct3D does not hold such a row to the declared size.** It reads what is bound, and zeros past the end of the view.
  Measured on 2026-12-29 on Windows 11 (build 26200), the same on an NVIDIA card and on Microsoft's software device, in
  a vertex and a pixel shader, through a view in a table and a root view. Metro Exodus counts on it: its shaders declare
  the matrices of 4 bones and are drawn with all those of a body.
- **WGSL does hold it:** a row past an array's end is another row of the array. So a buffer read at a row the shader works out is
  declared with 4,096 rows, 64 KiB, the largest that Direct3D has. One read only at rows known in the code keeps
  its declared size.
- **The host binds 64 KiB** from where the view begins. A buffer that may hold constants has 64 KiB of zeros behind it. A
  row past the view's end but inside its buffer therefore gives what the buffer has there, and not Direct3D's zeros: the size of
  a binding is the layout's, not the draw's.

`tests/run.sh d3d12gfx` (`fixtures/d3d12/rows.c`).

## The elements of a vertex

A program's input layout says where each input of the vertex shader is and in which format. The host matches them by
semantic name and index.

- **Another kind of number.** An element of 32-bit numbers (`R32` to `R32G32B32A32`, float, unsigned or signed) whose
  input the shader declares as another of the three gives the shader its bits. WebGPU refuses the pair, so the host
  gives the element the format of the shader's kind. A component the element does not have is then WebGPU's default for
  that kind: a fourth one is 1 of the shader's kind. An element of smaller numbers of another kind stays refused.
- **An input named twice.** A WebGPU pipeline takes one element for an input: the first in the layout counts. This is our
  choice. What Direct3D 11 does with such a layout is not known to us.
- **More than 16 inputs.** Direct3D allows 32, and WebGPU's default is 16. A host asks for what the adapter has
  (`maxVertexAttributes`: 30 in Chrome on an NVIDIA card). A shader with an input at a location past the device's limit is
  refused.

`tests/run.sh d3d11numbers d3d11numbersgfx` checks both.

## The number of a vertex and of an instance

`SV_VertexID` is an indexed draw's index, or counts from 0; `SV_InstanceID` counts from 0. A draw's base vertex, first
vertex and first instance say where in the vertex buffers its data is and are in neither number (the Direct3D 11.3
functional specification, 8.16 and 8.18). WebGPU's `vertex_index` and `instance_index` count them. A translation says
`vertex_index` and `instance_index`, each only where the code declares the number (a signature may name one that the
code does not read), and the host makes them Direct3D's:

- **The host draws with a base vertex (first vertex) of 0** when the vertex shader reads the vertex's number, and with
  a first instance of 0 when it reads the instance's. It binds the vertex buffers further on instead: a buffer of
  vertices by the base vertex times its stride, a buffer of instances by the first instance times its stride. The end of
  what is bound stays where it was, and so do the index buffer, a buffer of stride 0 and one the shader reads nothing
  from. A buffer of vertices that ends before an indexed draw's base vertex reads zeros. The next draw's buffers are
  bound from where that draw has them.
- **The shaders are Direct3D's**, 11 and 12, DXBC and DXIL. Vulkan's `VertexIndex` and `InstanceIndex` count the first
  ones, as WebGPU's do, and OpenGL's `gl_VertexID` counts the base vertex: such draws, and those of a shader that reads
  neither number, are given to WebGPU as they are.
- **Not done, and the log says so once**: an indirect draw, whose first vertex and instance only the GPU knows; a
  negative base vertex that would start a buffer before the GPU buffer it is in; a first vertex or instance past a
  buffer's end, where WebGPU refuses the draw. The numbers then count the first ones. (A shader could subtract the
  base instead. It would need the base as a uniform, written and bound again for each such draw, also where a
  buffer's offset alone does it now, and an indirect draw's would have to be copied outside the render pass.)

Node's null back end draws nothing and counts these draws as any other. `tests/run.sh d3d11numbers d3d11numbersgfx`.

## A geometry shader of points

WebGPU has no geometry stage. Three kinds of geometry shader are drawn without it. The first takes points and makes at most
one triangle strip of each. It and its vertex shader become one vertex shader, called once for each vertex that the
strip may have. M is the shader's greatest number of vertices (`dcl_maxOutputVertexCount`).

- **The draw.** An instance is a point, so the vertex buffers step by instance. A draw of n points and i instances is i
  draws of M vertices and n instances with topology `triangle-strip`, the k-th from vertex k * M on. In one draw the
  strips of a point would join. The point's data is read by WebGPU, also from a buffer a compute shader wrote.
- **The numbers.** `vertex_index % M` is the vertex this call returns, `vertex_index / M` the app's instance
  (`SV_InstanceID`), and `instance_index` the point (`SV_VertexID`), without the draw's first one: the vertex buffers
  are bound further on, as [above](#the-number-of-a-vertex-and-of-an-instance).
- **The code.** A call runs the vertex shader, gives its outputs to the geometry shader by register, and runs that up to
  its (`vertex_index % M`)-th emit. An emit may be in a loop or a branch. When fewer are emitted, the call returns the
  last one, so what is left of the strip has no area. When none is, it returns (2, 2, 2, 1), outside the clip volume.
- **The bindings.** Both stages have a `b0`, a `t0` and an `s0` of their own. The geometry shader's are in the same
  groups, 200 further (`t3` is `@group(1) @binding(203)`), and in the JSON they have `vis: 4`
  (`D3D12_SHADER_VISIBILITY_GEOMETRY`): the host takes them from the tables of that stage.
- **The names.** The translation is named `<vertex shader's digest>+<geometry shader's>`, and its JSON has `points`: M.
  A builder makes none, as it does not know the pairs. A host translates a pair at its first pipeline and may keep it.
  An image may hold what a host kept, as the two files of any shader (`shaders/<name>.wgsl` and `.json`): a host reads
  them where it has not the app's bytes yet, which is when it makes a record's pipelines at the start.
- **The cost.** The geometry shader runs M times where Direct3D runs it once.
- **Another geometry shader of points** is drawn as [one that makes triangles](#a-geometry-shader-that-makes-triangles):
  one with an emit after a cut, with instances (`[instance(n)]`), one that writes a slice of the target, or reads or
  writes `SV_PrimitiveID`.
- **What is left out, and said once** (the draw is skipped, never drawn without its geometry shader), of both kinds: an
  indexed or an indirect draw of points; one with a vertex buffer that steps by instance; more than 12 constant
  buffers, 10 other buffers, 16 textures or 16 samplers in both stages together; and what the other kind leaves out.

`tests/run.sh d3d11points d3d11pointsgfx`.

## A geometry shader that passes a triangle on

The second kind takes a triangle and gives the same triangle. Direct3D before 11.3 let only a geometry shader choose the
layer of the target, so many do that and no more. The pair is drawn as its vertex shader with the outputs named again:

- **What it must be.** Three vertices in, one triangle strip of three out, in the same order. The code is `mov`s from the
  inputs, literals and temporaries, three emits, and at most a cut at the end. Each component of an output comes from
  the same component of an input of its own vertex, or is the same literal in all three. The layer may come from any of
  the three vertices.
- **The draw** is the app's: a list or a strip of triangles, indexed, instanced or indirect as it is. (A strip with
  adjacency is not drawn.)
- **The module** is the vertex shader's, named `<vertex shader's digest>+<geometry shader's>`, without `points`. An
  output the geometry shader does not write is not there; one the vertex shader does not give reads 0.
- **Every other one of triangles** is the third kind's: one that calculates, reads a constant buffer, a texture or
  `SV_PrimitiveID`, has a branch or a loop, changes the order of the vertices, leaves one out or makes more.

**In DXIL** the pair is found by `web/gpu/dxil-geometry.js` in the geometry shader's SPIR-V, by the same rules, and one more form is taken:
several triangles, each the same as the first, the k-th to layer k. The layer's number may be in flat outputs too. The WGSL ends with
`// (the layer: each of the first <n>)` then, and `layered()` puts the pass's own layer there: each layer's pass draws the triangle once. Such a
shader has no form for several layers a pass. The layer that a pixel shader reads is a flat input at the register its signature gives it.
One that calculates is [the third kind](#a-geometry-shader-that-makes-triangles) in DXIL too. `tests/run.sh dxil`.

`tests/run.sh d3d11layers d3d11layersgfx`.

## A geometry shader that makes triangles

The third kind is any geometry shader of points, lines or triangles that makes triangle strips, with whatever
calculation, loops, cuts and instances. The pair is one vertex shader again. It is called for each corner of each
triangle that the geometry shader may make, and reads the vertices itself.

- **The calls.** T triangles is the most that one primitive may give. Where the code shows that every strip has the same length L (each
  cut stands after L emits with no branch or loop between them, or there is no cut), T is L - 2 for each L of the shader's
  greatest number of vertices. Otherwise any three emits that follow each other may be a triangle, and T is that number
  less 2; the shader counts its cuts as it runs. The JSON has `primitives`: `vertices`, how many a primitive has, and `calls`, 3 * T times
  the geometry shader's instances.
- **The draw** of p primitives is one of p * `calls` vertices with topology `triangle-list`, without indices, and with
  the app's instances. A call runs the vertex shader for each vertex of its primitive that the geometry shader reads,
  then the geometry shader up to the last vertex of its triangle, and returns its own corner. A triangle that is not made
  is at (2, 2, 2, 1), outside the clip volume.
- **The order** is Direct3D's: primitive by primitive, and in a primitive as they are emitted. In a strip every other
  triangle has its last two corners the other way round, so that it faces as the others do and its first vertex stays
  first. That holds for the strips made and for a strip of triangles drawn.
- **The numbers.** `SV_VertexID` and `SV_InstanceID` are Direct3D's, for an indirect draw too. `SV_PrimitiveID` counts from 0 in each
  instance; an index that cuts a strip does not begin it again. `SV_GSInstanceID` is the geometry shader's instance.
- **The layer** (`SV_RenderTargetArrayIndex`) is the one of the triangle's first vertex, as Direct3D takes it. The pair
  is then drawn [once for each layer](#a-layer-of-the-target).
- **The vertices** are read from the app's vertex and index buffers, bound as storage buffers that are only read:
  the buffers of the slots that the shader has inputs from at `@group(1) @binding(460)` and on, in the order the
  layout first names them, and the indices at `@binding(476)`. In a translation's file the functions `_primitive` and
  `_inputs` are empty of this. The host writes them for the topology, the indices' width and the vertex layout
  (`readingVertices()` of `web/gpu/dxbc2wgsl.js`), so each layout is a module of its own. The formats are those of a
  [typed buffer](#typed-buffers), and an element of any stride and step is read, from whatever byte it begins at. What is past a buffer's end, and a
  slot with no buffer, reads zeros.
- **Where a draw begins** is in a vertex buffer of stride 0 in slot 0, 32 bytes, two `vec4<u32>`: the first index, the base
  vertex (the first vertex without indices), the first instance and 0; then for each buffer the bytes from the multiple of 256 it is
  bound from to its first, a byte each. So nothing is made anew for a draw but, where its buffers moved, a bind group. For an
  indirect draw a small compute pass before it makes these 32 bytes and WebGPU's arguments from the app's. That ends the render
  pass.
- **The bindings and names** are those of [a geometry shader of points](#a-geometry-shader-of-points). A host whose
  adapter gives a stage 10 storage buffers has room for those of both shaders, the indices and the vertex buffers
  together; where they are more, the shaders' own go [through a texture](#the-module) first.
- **The cost.** The geometry shader runs `calls` times for a primitive, and the vertex shader up to three times as often, once more for
  each layer. The two shaders of Gothic 1 Remake: Nyras Prologue that this was made for take 18 and 24 calls.
- **What is left out, and said once with the reason** (the draw is skipped): a geometry shader of lines or triangles
  with their neighbours, or of patches; one that makes points or lines; one with more than one stream, with stream
  output; one that writes buffers or textures; a draw whose topology is not the geometry shader's; one with
  more storage buffers than the device gives a stage; one with inputs from more than 16 vertex buffers; a strip drawn
  by more than 1,024 indices, as each call looks for the strip's start among the indices before its own; an
  indirect draw of an indexed strip; one that writes `SV_IsFrontFace`. `SV_ViewportArrayIndex` is dropped, as [below](#a-layer-of-the-target).

**In DXIL** (`trianglesOfDxil`, `web/gpu/dxil-geometry.js`) the two shaders are translated each for itself, and the WGSL of the geometry shader is
put into its vertex shader's module. The rules are the same. A geometry shader of shader model 6 has a run-time translation only on the native
host, or one made from the pair that `SW_SHADER_DUMP` writes.

`tests/run.sh d3d11geometry d3d11geometrygfx dxil d3d12gfx`; the page's log counts these draws (`gpu geometry: ...`).

## The number of a primitive

A pixel shader may read `SV_PrimitiveID`. Direct3D 11 takes it from the geometry shader where there is one, and else counts
the primitives of an instance.

- **With a geometry shader that writes it** the pixel shader reads what was written for the triangle's first vertex. The JSON
  of the pair has `"primitiveId": "<location>:<component>"`: it is an output at its register, whose location is then flat
  and of `u32`, with what else is in it. The JSON of a pixel shader that reads the number has `"primitiveId": true`, and its WGSL a
  comment, `// (SV_PrimitiveID)`, at the line that sets it to 0. `primitiveIdFrom()` of `web/gpu/dxbc2wgsl.js` makes the
  shader again with that location as an input, for each location and component met.
- **Without one, or with one that does not write it,** it reads 0: WebGPU does not count primitives. The translation's
  notes say so. The location is not declared then, as the vertex shader may have another output there.
- **An older translation** of the pixel shader, without the comment, reads 0 in both cases, and the log says so once. It goes with
  the next build of the image.

`tests/run.sh pipelines d3d11geometrygfx`.

## A layer of the target

A vertex shader may choose which layer of the target its triangle goes to (`SV_RenderTargetArrayIndex`): a slice of an
array or of a volume, a face of a cube. WebGPU draws into one layer a pass and has no such output. The host draws once
for each layer of the bound view, and the shader leaves out what belongs to another:

- **The module.** The JSON has `"layer": true`. The WGSL ends with a comment that marks the place,
  `// (the layer: <register>.<component>)`: as it stands, everything goes to the layer the pass draws. `layered()` of
  `web/gpu/dxbc2wgsl.js` puts there what moves a vertex of another layer to (2, 2, 2, 1), outside the clip volume, and
  adds an input, `vec2<u32>`: the pass's layer, and how many the view has.
- **The input** is a vertex buffer of stride 0, in a slot and at a location the pipeline leaves free. So it takes no binding, and one
  pipeline serves every layer. Where there is no free one, all goes to the first layer, and the log says so once.
- **Which layer.** It counts from the view's first slice. One out of the view's range goes to the first (the Direct3D
  11.3 functional specification). The pixel shader reads the number as it was written, in range or not. With
  several targets, or a depth buffer, each pass has the same layer of all of them, and there are as many as the view with
  the fewest has.
- **One layer a triangle.** Direct3D takes the first vertex's number. The module takes each vertex's own, so the three must
  be the same. A triangle whose vertices disagree is drawn wrong, and nothing says so. (A pair with
  [a geometry shader that makes triangles](#a-geometry-shader-that-makes-triangles) takes the first vertex's.)
- **What stays.** The numbers of vertices and instances, indirect arguments, the tests, and an occlusion query's count:
  each triangle has pixels in one pass only. A pass begins with the layer's clear, as any.
- **The cost.** The vertex shader runs once a layer for every vertex, and each layer is a pass. Draws one after another into the
  same views share the passes: they are kept, and played into each layer when the pass would end. Within a layer their
  order stays. A draw that writes a buffer or a texture, that a query counts, or whose depth test was
  [put into the shader](#the-tests-before-the-shader) gets passes of its own. 400 draws into 64 slices of two volumes on an
  Apple GPU: 1,691 ms with a pass each, 45 ms shared. A view of one layer is one draw in the pass that is open, and so
  is every draw whose shader names no layer: no pass is added to those. The page's log counts them at the end
  (`gpu layers: <n> draws ..., in <n> passes (<n> of several layers each, <n> times over a strip of the layers)`).
- **Several layers a pass.** A pass costs an M1 about 60 us, however little is drawn in it. Where it changes nothing, the
  passes that draws share have several layers each, every layer's targets as attachments of their own: with two targets
  four layers, WebGPU's 8 attachments (fewer where the device's `maxColorAttachmentBytesPerSample` says so). A second
  pipeline does this, made in the background beside the one for a layer a pass, which draws until it is there. Its
  vertex shader (`|l=<layers>:<location>`) gives the triangle's place among the pass's layers as an output, and its pixel
  shader (`|l=<layers>:<location>:<targets>`) gives the other layers zeros.
  - *When.* No depth buffer, one sample, and each target written is blended so that zeros leave it: `add` or
    `reverse-subtract`, the destination's factor `one`, `one-minus-src` or `one-minus-src-alpha`, the source's not of the
    destination. (Zeros added to -0 give 0: the one difference.) All draws of the pass must be so, else it has one layer.
  - *How much is drawn.* Each pixel is blended into every attachment, about 0.1 ns more on an M1. So a pass has one layer
    when its draws could cover more than 524,288 pixels a layer, the mean of all layers. Every triangle counts as a whole
    layer, in whichever draw it is, so many small ones have a layer a pass too. So has an indirect draw: how many
    triangles it has only the GPU knows.
  - *Measured* on an M1, `layers.exe bench` (fixtures/d3d11-layers), two volumes of `R16G16B16A16_FLOAT`, the median of 60
    frames in three runs: 14 draws of 20 slices each into 320x180x200, 12.1 to 16.3 ms with a layer a pass, 2.9 to 4.3 ms
    so; 11 draws of 32 slices into 64x64x64, 4.5 to 4.9 ms and 1.2 ms. With 14 draws of all 200 slices it stays at a layer a pass.
    The count of triangles is a bound: 9 draws of all 200 slices, rectangles of two triangles that do not overlap, stay so
    as well, 11.3 to 11.6 ms where four layers a pass took 7.6. One draw of 6,200 rectangles, most of them in one slice,
    takes 22.0 to 22.2 ms so, and 39.1 with four layers a pass.
  - *Not taken for colours:* one pass into an atlas of the layers, copied in and out (for depth alone it is: below). It takes draws that do not add as well, but for
    320x180x200 it took 6.7 to 10.4 ms where a layer a pass took 12.5 to 15.8, and four layers a pass 4.1 to 9.3 (a page of
    WebGPU calls alone, not kept); its atlas has 176 MiB, or 44 MiB in four parts. With layers of 4 MiB the copies cost
    more than the passes.
- **Depth alone.** A pass that shares its draws and has a depth buffer but no colour target (a cube of shadows, all faces
  in one draw) is drawn in one pass over a strip: a depth texture with all layers, one under the other. So the vertex shader
  runs once for a vertex, not once a layer. Then each layer's rows are drawn into the layer by a pixel shader that
  writes the depth: WebGPU copies depths by whole levels only.
  - *The strip.* Layer k begins at row `k * pitch + 8`, with `pitch` the layer's height plus 17, less its lowest bit: an even row,
    so the 2x2 pixels of a derivative stay. The vertex shader (`|t`, `overStrip()`) moves the triangle to its layer's rows and
    cuts it 8 rows outside of them, with two clip distances after the shader's own. Its input beside the instances is the
    layer's height and how many there are. A pixel shader that reads its position gets the layer's first row from it
    and reads the position in the layer (`|t=<location>`, in both stages).
  - *What stays.* The pass's clears; a layer that is loaded, cleared to another depth than the others or drawn into before
    in the pass is drawn into the strip first. The stencil is not touched.
  - *What differs.* A GPU puts a triangle's corners at the nearest 1/256 of a pixel, and over a strip that may be the next one
    up or down. So a depth differs by its last bits, or by up to 1/256 of what the triangle's depth changes from one row to the next:
    1.6e-4 on an M1 for 0.04 a row. A few pixels at the edges of triangles are drawn in one form only, or have another
    triangle's depth, 0.13 away: of 60 triangles in perspective, cut at the eye, 1 and 2 of 222,770 on an M1. It is more
    where they reach far out of the layer, since they are cut elsewhere: of 100 thin ones a hundred times the layer's size, 12 of
    30,246. A map of shadows is compared with a bias larger than most of this.
  - *Depths that are tested against.* An equal test against such depths fails for most pixels: on an M1, 18 in 100 passed.
    So a depth buffer that something else is drawn against (colours, a stencil, a query, a shader that writes) is
    never drawn so, from the first such draw on, and each has a pass a layer in its first two frames, in which such draws are
    met. One that no shader has read has a pass a layer too: its depths can only be there for such draws. *What is
    left:* a program that has a shader read the depths, and tests against them for the first time after the
    second frame, sees pixels missing until it draws the depths again: for one frame if it draws them in each, for good if it
    keeps them. Nothing mends depths that a strip wrote.
  - *When.* Every pipeline of the pass writes depth alone, without a stencil, a test for equal depth or more than 6
    clip distances, one sample, triangles; every viewport and scissor is the whole layer; the layers after the first that are cleared are
    cleared to one depth. A shader has read the depth buffer. The format is `depth16unorm`, `depth32float` with or without a stencil, or `depth24plus`
    on Apple's GPUs and SwiftShader, which hold it as 32-bit floats. The strip is within the device's texture size and has
    at most 8,388,608 pixels. The device has `clip-distances`.
  - *How much is drawn.* A strip is cleared, stored, read and stored again, about what a vertex costs an M1 for each pixel. So it is
    taken when the vertices it saves, (layers - 1) times those of the draws, are at least as many as its layers' pixels, and at least
    1,048,576. An indirect draw counts as 262,144, a guess: how many it has only the GPU knows. For a cube that is 1 such draw at
    256 pixels a side, 2 at 512, 5 at 1024. With small meshes that is many too many, which costs little at 256 and 512 and can
    lose at 1024 (below). Asking for more draws there would not help: the case that loses has 30.
  - *Until it is there.* The pipelines are made in the background, one at a time and none while a draw's own is being made. A pass has a
    layer a pass until all of its own are there. They are in the record of pipelines, so a second start has them ahead.
  - *Memory.* Strips are kept by format and size, 64 MiB in all, and let go 64 frames after their last use.
  - *Measured* on an M1, `layers.exe faces bench`, five cubes a frame of `D32_FLOAT`, ms of GPU time, the two forms by turns in one
    run (the range of four medians of 60 frames each). Draws are indirect but for the 20,000; triangles are those of one draw into a face.

    | pixels a side | draws | triangles | each face covered | a pass a layer | over a strip |
    |---|---|---|---|---|---|
    | 256 | 1 | 12 | 2 times | 3.6 to 5.6 | 2.7 to 4.6 |
    | 512 | 30 | 1,000 | 2 times | 8.6 to 8.7 | 3.4 to 4.5 |
    | 512 | 30 | 1,000 | 2 times, old depths loaded | 8.3 to 8.8 | 2.8 to 3.7 |
    | 512 | 30 | 300 | 8 times | 5.0 to 6.0 | 3.4 to 3.6 |
    | 512 | 1 | 20,000 | 2 times | 4.7 to 6.2 | 2.7 to 3.1 |
    | 1024 | 5 | 12 | 2 times | 3.8 to 6.2 | 3.5 to 3.8 |
    | 1024 | 5 | 12 | 2 times, old depths loaded | 3.7 to 6.0 | 3.6 to 4.8 |
    | 1024 | 30 | 300 | 2 times, old depths loaded | 4.9 to 5.9 | 4.9 to 6.0 |
    | 1024 | 30 | 300 | 8 times (two runs) | 4.6 to 5.8 | 5.1 to 6.1 |
    | 1024 | 30 | 1,000 | 2 times | 8.7 to 8.8 | 4.8 to 4.9 |
    | 1024 | 30 | 1,000 | 8 times | 8.5 to 8.9 | 7.1 |
    | 1024 | 30 | 1,000 | 30 times | 8.7 to 9.1 | 12.2 to 12.4 |

    So at 1024 it is about even with few or small meshes, and loses as the faces are covered more often. Nothing tells the host
    how much a draw covers.
  - The page's log says once for each size which it was, and why not:
    `gpu: depth alone into <n> layers of <w>x<h>: one pass over a strip`, or `: a pass a layer: <why>`; its last line on
    layers has `<n> times over a strip of the layers`. `globalThis.__layersInPasses = true` in the page (not in the app's workers: the back end is on the page's thread) has a pass a
    layer from the next pass on (a test's switch).
- **`SV_ViewportArrayIndex`** is dropped: everything goes to the first viewport, and the log says so once.

Direct3D 11's `D3D11_FEATURE_D3D11_OPTIONS3` is answered with yes
(`VPAndRTArrayIndexFromAnyShaderFeedingRasterizer`), which claims the viewport too. Direct3D 12's option of the same name
is answered with no; a shader of shader model 5 that names a layer is drawn the same way there, which no test covers.

Node's null back end draws nothing and counts such a draw as one. `tests/run.sh d3d11layers d3d11layersgfx`.

## Clip and cull distances

- **`SV_ClipDistance`** in a vertex shader is WGSL's `@builtin(clip_distances)` (WebGPU's feature `clip-distances`),
  an array of up to 8, in the order of the elements' semantic index, then register and component. Such a module
  begins with `enable clip_distances;` and its JSON says how many (`"clipDistances": 2`).
- A builder translates as if the device had the feature. A host whose device does not have it takes the builtin
  out of the module (`withoutClipDistances` in `dxbc2wgsl.js`) and says so once: the shader then draws as if no
  distance were negative. `pisco`'s page asks the adapter for `clip-distances` when it has it.
- The register of a clip distance is a varying too, at its `@location`, so a pixel shader that reads
  `SV_ClipDistance` as an input (Direct3D lets it) links with the vertex shader.
- **`SV_CullDistance`** is dropped, with a note. WebGPU has no cull distances, and a clip distance cannot stand in
  for one: it would cut away part of a primitive that a cull distance keeps whole. A primitive that Direct3D would
  cull is drawn. None of BioShock Remastered's 18,460 shaders writes one.

## Storage textures

A shader names the type of a `RWTexture2D`'s elements (`float4`, `uint`), not their format, and WGSL wants the format. A
translation declares one the type allows (`rgba16float`, `rgba8unorm`, `r32float` for one that is read too), and the JSON
has it as `format`. A host makes the shader again with the format of the view that is bound, for a compute shader and for
a pixel shader. Where the device cannot store into that format, the dispatch or the draw is left out and counted with
both formats: WebGPU would refuse the bind group, and with it all the commands of its list.

A view may hold another kind of number than the shader's type: `uint` stored through an `R32_FLOAT` view, `float4` through
an `R32G32B32A32_UINT` one. WGSL's stores and loads want the texture's own kind, so the host puts a `bitcast` around
them. The shader's bits are taken as a number of the texture's kind, which is then stored in the view's format, and the
other way round for a load. This is our choice: Direct3D 11's debug layer has a warning
for such a pair (`DEVICE_UNORDEREDACCESSVIEW_RETURN_TYPE_MISMATCH`), and what it gives we have not measured.

WGSL has no atomics on a texture, and WebGPU no view of a texture in another format of the same size, as Direct3D 11's
`R32_UINT` view of an `R16G16_TYPELESS` texture is. In both cases a compute or a pixel shader has the texture's texels as a buffer
of words at the texture's binding, `var<storage, read_write> u<n>: array<u32>` (or `array<atomic<u32>>`), and their size at
binding 64 + n, `var<uniform> u<n>_size: vec4<u32>`: x, y, layers or depth, and the words from a row to the next. The
buffer's last word is for the places outside the texture. For atomics the translation declares it so, with `texels` in
the JSON; for the view the host changes the declaration when the view is bound. The host copies the texels to the buffer
before the dispatch, if the texture was written since, and back after it; for a pixel shader before and after the render
pass. This is for formats of 4 bytes a texel; a dispatch or a draw with another is left out and counted.

A shader resource view may read a texture's bits in another format too, `R16G16_UNORM` of what was written as `R32_UINT`.
The host then reads it through a texture of the view's format with the same bits, copied when the texture was written
since. A 16-bit normalized format that a shader samples with a filter is read through a copy in 32-bit floats, as WebGPU
does not filter it, and a depth buffer's stencil through a copy with the stencil in green. A pair of formats without a
copy is read in the texture's own format, and the log names it once. `gpu copies:` in the page's log counts them.

A depth buffer read as floats (`R24_UNORM_X8_TYPELESS`, `R32_FLOAT`), and a float texture compared against as a depth,
are read through a copy too, a pass for each level and layer. Only those written since are copied: a draw or a clear of a
view counts for the view's level and layer, any other write for all of them, and a write of the stencil alone for none.
A depth buffer needs no copy where the shader only loads from it (`ld`, no sampler) and takes the first component alone:
WebGPU binds it as floats that are not filtered, and leaves the other three components open, which Direct3D gives as 0, 0
and 1. The copy stays where the view has a level that is the draw's own depth buffer, as a pass cannot write and read one.

## The outputs of a pixel shader

An output may be another kind of number than the target it goes to: `float4` into an `R32_UINT` target, `uint` into an
`R32_FLOAT` one. WebGPU makes no pipeline of such a pair. The host makes the shader again with the output of the target's
kind and a `bitcast`, so the target gets the shader's bits as a number of its own kind. This is our choice: Direct3D 11's
debug layer has a warning for the pair (`DEVICE_DRAW_PS_OUTPUT_TYPE_MISMATCH`), and what it gives we have not measured.
A depth (`SV_Depth`) without a depth buffer goes nowhere in Direct3D 11, and WebGPU makes no pipeline of that either: the
host makes the shader again without it (`d3d11targetlessgfx`; not of a SPIR-V shader, whose draw is left out).
`tests/run.sh d3d11numbers d3d11numbersgfx` checks it, and `d3d11viewsgfx` with a texture stored into at the same draw.

## An input the vertex shader does not give

A pixel shader may read an input that the vertex shader it is drawn with does not give: a depth pass whose vertex shader
gives the position only. Direct3D 11 draws and leaves the value open; its debug layer has a message for the pair
(`DEVICE_SHADER_LINKAGE_SEMANTICNAME_NOT_FOUND`). WebGPU makes no pipeline of it. The host makes the pixel shader again
without the input, and reads zeros in its place. The zeros are our choice. `tests/run.sh d3d11numbers d3d11numbersgfx`
checks it.

## How an input is interpolated

Direct3D says in the pixel shader alone how an input is interpolated: in perspective or not, at the pixel's centre, its
centroid or each sample, or not at all. WebGPU wants the vertex shader's output to say the same, and makes no pipeline
where the two differ. A translation of a vertex shader says `perspective, center` of its floats. So the host makes the
vertex shader again for a pixel shader that reads an output in another way, with the pixel shader's.

A Direct3D 11 vertex shader may have 31 outputs beside the position; WebGPU passes on 16, or what the adapter allows,
which a host asks for (`maxInterStageShaderVariables`). Where a vertex shader has more, the same form leaves out the
outputs that the pixel shader does not read. `tests/run.sh d3d11numbers d3d11numbersgfx` checks both.

## Volumes of blocks, and many targets

A host asks its device for the feature `texture-compression-bc-sliced-3d` where the adapter has it: without it a 3D
texture of a block-compressed format, which Direct3D 11 has, cannot be made. It also asks for the adapter's
`maxColorAttachmentBytesPerSample`. WebGPU's default is 32 bytes a pixel over all targets; Direct3D 11 has no such limit,
and five targets of `R16G16B16A16_FLOAT` are 40. A pipeline over the adapter's limit is refused, and the log says so.

## A view of another shape

A Direct3D 11 draw runs even where a shader declares one kind of texture and a view of another is bound: a slot left as
an earlier pass set it. What the shader reads there is undefined. WebGPU refuses such a view, with it the bind group,
and with that the whole list of commands. So the back end decides (`web/gpu/view-shape.js`), when a binding is first
worked out:

- **It reads zeros, as an empty slot does,** where the texture cannot serve: a cube or an array of cubes of a texture
  that is not square or has fewer than 6 layers from the view's first one, a volume of a 2D texture, one of several
  samples as one of one sample (and the other way round), integers of a float format (and the other way round), a level
  or a layer the texture does not have. This is our choice, not Direct3D's rule.
- **It reads the cube** where the view has fewer layers than one and the texture has the 6: also our choice.
  `D3D11_TEXCUBE_ARRAY_SRV` counts cubes; the record has layers (`NumCubes` times 6, -1 for the rest).
- **A draw that would write such a texture is left out,** and counted with its reason (`gpu skipped`).

The log names each kind once, with the shader, the slot and the view as the program made it.

## A buffer a draw's shader writes

A pixel shader may write buffers (`u<n>`), and the next draw into the same targets may read them: through a view, as a
vertex or index buffer, or as an indirect draw's arguments. Direct3D runs the draws in order. WebGPU takes a render
pass as one use of each buffer, and refuses every command of a list in which a pass both writes and reads one.

- **The pass is cut.** Where a draw reads a buffer that an earlier draw of the pass wrote, or writes one that was read,
  the host ends the render pass and goes on in a new one, which loads the targets. It also ends the pass open at the
  first write of a buffer by a draw. Draws that only read it, or only write it, stay in one pass. A Direct3D 11 draw
  whose shader also loads from the buffer it writes (`loads` in the JSON; an atomic alone is none) begins a pass when a
  draw before wrote there: WebGPU does not order the draws of a pass by what they store, and Direct3D 11 does.
  Direct3D 12 has barriers for that, which are not looked at. Not done: two draws of a pass that only store, at the same
  place: which of them is last is not promised.
- **Written and read in one draw.** A buffer bound at `u<n>` of the draw or dispatch and at `t<m>` too: the read view
  reads zeros, and the log names the shader and both registers once. Direct3D 11 takes the read view away as soon as
  the buffer is bound to be written, and its slot stays empty until the app sets it again; here it is only empty for
  the draws and dispatches that have both. A vertex buffer in a slot that the pipeline does not have is not bound, so
  it may be written. Not done: a buffer that one draw both writes and takes vertices, indices or arguments from.
  WebGPU refuses that list.
- **Nothing bound.** An empty `t<n>` reads zeros, also after a shader has stored something at an empty `u<n>`.

`tests/run.sh d3d11writes d3d11writesgfx` checks it.

## A texture that is read and written

WebGPU takes a render pass, and each dispatch, as one use of each level and layer of a texture (of a volume: of each
level, all its slices). It refuses every command of a list in which one is both read and written: by a draw that reads its
own target, or a level of it, or that reads a texture a shader writes. Direct3D 11 never has such a pair: where a view to
write is bound (a target, a depth buffer, `u<n>`), it takes away each read view that has a level and layer of it.

- **It reads zeros.** A read view of a Direct3D 11 draw or dispatch that has a level and layer which the same draw or
  dispatch has as its target or writes through `u<n>` reads zeros, as an empty slot does, and the log names the shader,
  the register and the texture once. The view is whole or not there: one of all levels reads zeros where one of them is
  the target. As with buffers, Direct3D 11's slot stays empty until the app sets it again; here it is only empty for the
  draws that have both. A view of other levels or other layers alone reads what is there.
- **The depth buffer** of a draw that does not write depth can be read by it, compared or loaded: the pass then only reads
  its depth. (Direct3D 11 wants a read-only depth view for that. The record does not say which kind it is, so an app that
  binds the other kind reads the depth, not zeros.) One that does write depth, and reads it as a float, has a copy of the
  depth from before the draw.
- **The pass is cut** where a draw reads a level and layer that an earlier draw of the pass wrote through `u<n>`, or
  writes one that was read, and before a Direct3D 11 draw that both loads and stores where an earlier one did.
- **A draw that writes its own target through `u<n>`,** or one level through two views, is left out and counted with its
  reason. Direct3D 11 does not allow the first.
- **Direct3D 12's rule** is by what the shader reads, not by the view: [host.md](host.md) says what is done there.

All of this holds too for a texture whose texels a shader has as words ([above](#storage-textures)), and for a read view
that the host reads through a copy in another format. The words are copied from the texture before the pass, and back when
it ends. Draws of one pass share them, and where the pass is cut before a draw that has the same words, they stay there
until the next one ends: draws that blend by hand cost a pass each, not a copy each.

## A draw without a target

A Direct3D 11 draw may have neither a colour target nor a depth buffer. It runs over its viewport, and what its pixel
shader writes to buffers and textures is its result. WebGPU has no render pass without an attachment.

- **What is given to it.** The pass has one colour target of `r8unorm`, as large as the viewport from the corner (up to
  the next multiple of 128, and no larger than the scissor rectangle asks), which is cleared as the pass begins and not
  stored. The pipeline's write mask for it is 0, and it has no blending and no alpha to coverage. Draws that follow each
  other without a target share a pass, when the first one's is large enough. The host keeps the last 8 such textures.
- **Its samples** are the rasterizer state's `ForcedSampleCount`, or the pipeline state's count, which is 1 in Direct3D
  11. WebGPU has 1 and 4: more than 1 is 4, said once. Direct3D 11 runs the shader once for a pixel of which any sample
  is covered. An M1 runs one that writes buffers or textures once for each of the 4 (measured in Chrome 159: 64 pixels, 256
  runs). A shader for which that matters (`once` in the JSON: it loads from what it stores to, or has atomics other than
  and, or, min and max) gets 1 sample, so a pixel whose middle is not covered is missed. The log says so.
- **The layer** a vertex shader chooses ([above](#a-layer-of-the-target)) leaves nothing out: there is none.
- **Left out** is one whose pixel shader writes nothing, outside of a query: nothing could tell that it ran. The log names
  each pair of shaders once. An occlusion query counts its samples, also without a pixel shader. Of a viewport that ends
  past the device's largest texture, what is past it is cut, said once.
- **A viewport larger than WebGPU has.** Direct3D 11's are up to 32,767 pixels each way, WebGPU's as large as the device's
  largest texture (16,384 on an M1). A draw with a larger one, with a target or without, is left out and counted, and the
  log says the size once: WebGPU would refuse the whole list for it.
- **In the pipelines' record** it is a pipeline like others, with the target `{"format":"r8unorm","writeMask":0}`.

`OMSetRenderTargets` takes the views to write from the pixel stage, as `OMSetRenderTargetsAndUnorderedAccessViews` with
none does. `tests/run.sh d3d11targetless d3d11targetlessgfx` checks this section and the one before.

## Typed buffers

A typed buffer (`Buffer<float>`, `RWBuffer<uint4>`) says in the shader only whether its elements are floats or
integers. What an element is, where the first one is and how many there are is the view's, which the shader does not
have. So a translation takes the view's format (`DXGI_FORMAT`) as a pipeline override, one for each typed buffer:
`t<n>_view` or `u<n>_view`, a `u32`. The place of the elements it takes from a uniform, a word for each typed buffer:

| Bits | |
|---|---|
| 0 to 7 | the bytes from the start of the range the host binds to the view's first element (0 to 255) |
| 8 to 9 | the bytes of that range past the view's last element (0 to 3) |

- The uniform is `_places`, an array of `vec4<u32>`, the resource of kind `places` in the JSON, at group 1, binding 480
  (481 in a pixel shader: stages may share their groups). A typed buffer's `place` is the number of its word.
- The place is not in the override because a pipeline is compiled for each value of one, and an app that keeps many
  arrays in one buffer has a view at another place for each draw. (Until 2026-12-25 it was: in Gothic 1 Remake 1,277 of
  1,624 pipelines had overrides, and were 898 without the places.)
- A stage without room for one more uniform buffer (it has 12, and one is kept for each texture it writes and for each
  structured or raw buffer it writes or asks for its size, [below](#structured-and-raw-buffers-that-start-anywhere)), one
  with more than 12 typed buffers, and a shader joined to a geometry shader have no such uniform and no `place`: the word is in the override, from bit 8 on. So it is
  in a translation of before.

- The JSON names it (`"texel": "t1_view"`) with the shader's class (`texelClass`: `f`, `u` or `i`), the value it has
  when a host does not set it (`texelDefault`: four words an element for a `t`, one for a `u`) and, for a `u`, whether
  the shader stores to it (`written`). A translation without `texel` reads four words and one, whatever the view.
- The view's first element is at its number times the bytes of an element, plus the bytes the view's words carry beside
  it (`GPU_VIEW_REST_SHIFT`, [rt/d3d12_cmd.h](../../rt/d3d12_cmd.h)): 0, or 4 or 8 for elements of 12 bytes in a Direct3D 11
  buffer with several copies. An app built before 2026-12-25 has 0 there.
- A host binds the view's range from a multiple of 256 bytes, in whole words, and sets the uniform and the override. It
  leaves out an override that has its default value, so the key of a pipeline (below) is the same as without typed buffers. An override
  that is set is in the key, in its stage's `constants`.
- An element past the view's last reads as 0 in the components its format has; a component the format lacks reads as 0,
  the fourth as 1. A store or an atomic there does nothing. `bufinfo` gives the view's count.
- A stored integer too large for its component becomes the largest it holds; floats are converted as for a render
  target. Atomics are for the formats of one 32-bit integer, as in Direct3D.
- Two threads may write halves of one word, so a store to a format of less than 4 bytes an element (`R16_FLOAT`,
  `R8_UINT`) needs atomics, and a buffer of them has another type in WGSL. A translation has no such stores: the host
  makes the shader again for the view (`smallStores` in `web/gpu/dxbc2wgsl.js`), with the buffer as atomics and a loop
  that puts the element into its word.
- A shader of signed integers may have a view of unsigned ones, and the other way round (a `Buffer<int>` with a view of
  `R32_UINT`): the format says how an element is read and stored, and the shader has its bits.
  It does so for a compute shader and for a pixel shader; a vertex shader's writes nothing.
- **Not done**: a view of floats for a shader of integers, one of integers
  for a shader of floats, and a format not known here read as zeros. `pisco`'s page says each once for a shader and a format.

## Structured and raw buffers that start anywhere

WebGPU binds a buffer from a multiple of 256 bytes. A Direct3D 12 view of a structured or raw buffer starts at any
element, and an app that keeps many small arrays in one buffer has few that fit. A translation counts from the start of
the range it is bound to, so the page draws Direct3D 12's pipelines with another form of it (`viewsAnywhere`,
`web/gpu/dxbc2wgsl.js`). The range starts at the multiple of 256 below the view. How the shader knows where in it the
view is depends on what it does with the buffer:

- **Only read**: the words before the view's first are the range's length in words modulo 64, which the shader has from
  `arrayLength`. That takes no binding and no pipeline of its own: a scene's instances are thousands of such views. The
  host makes the length say so, so up to 63 words after the view are bound too. A read in those, or in the words before
  the view (an index of -1), gives what is there, where Direct3D gives 0.
- **Written, or asked for its size** (`bufinfo`): a uniform beside the buffer, at its binding + 330, has the words before
  the view and those after it. The range of a written one ends with the view, so a write past the view does not reach the
  data beside it. It may land on a word of the view itself, its last one where the browser clamps an index, and a read
  there gives that word: Direct3D 12 drops the write and reads 0. Direct3D 11's views do the same as these. The host has all the uniforms' values in one buffer made once, and binds the place in it.
- A stage has 12 uniform buffers, one of them kept for each texture a compute shader writes (it may become a buffer of
  words, which needs its size). A shader without room for one more falls back to the first way, whose size is up to 63
  words too large. So does a geometry shader joined to its vertex shader.

Typed buffers have a rule of their own (above). A shader without a structured or raw buffer has no such form. The form is
of `pisco`'s own translations of DXBC, and of DXIL's, whose buffers may have elements of two or four words: an index and
the place where the view starts are counted in elements then. Direct3D 11's views go through the translation as it is: one that does not start at
a multiple of 256 is not bound, and what a read past its end gives is the browser's to say: a word of the view, or 0. `tests/run.sh viewplaces d3d12gfx` checks it.

## Direct3D 12's shaders in a browser

DXIL is translated once for both hosts: dxil-spirv makes SPIR-V, `web/gpu/dxil-prep.js` rewrites it, naga makes WGSL. In a page both are WebAssembly in workers
(`web/browser/dxil-pool.js`), fetched at the first such shader. The WGSL is then fitted to the device (`web/gpu/dxil-device.js`):

- **A number of 64 bits** is a pair of 32-bit ones. The atomics of it a browser has are the max and the min of a pair in a buffer, which do not say what was there (`atomic-vec2u-min-max`): a shader that only asks for that gets
  it, and one that also asks whether the texel is nearer already is answered 0, so it always stores. Any other use, or a device without the feature, refuses the shader,
  by name in the log. Without the feature the app is not told that it has 64-bit atomics on textures.
- **A texture with atomics** is kept in a buffer of words while shaders write it, and is copied back before it is next used as a texture.
- **An indirect dispatch of more than 65,535 groups a side** is left out by a browser without an error. Every one is looked at on the GPU before it runs (`web/gpu/wide.js`), and folded where it is too large: into
  rows of at most 65,535 groups. A uniform tells the shader what the app asked for, and it works out each group's and thread's number from that; groups past the last return at once, and a shader that asks how many
  groups there are is told the app's number. This holds for x, y and z, up to 4,200,000,000 groups in all. A shader that has all its 12 uniform buffers already has no room for that one: it is not folded, and the log
  names it. An app's own (direct) dispatch of so many is refused with a WebGPU error, as before.
- **More storage buffers than a stage has** (16): of those that are only read, the ones the shader reads in the fewest places are read through textures.

## Barriers

- **A group sync** (`sync` with the group's threads) is `workgroupBarrier()`, after `storageBarrier()` when it is for
  unordered access views too. WGSL takes one only where it can see that every invocation of the workgroup comes, and
  it sees nothing in a register or in shared memory; Direct3D's compiler has checked the same. So each condition that
  decides whether, or how often, a group sync is reached is taken from the group's first invocation, and every
  invocation reads that (`_same`, over `workgroupUniformLoad`): the conditions of the `if`, `switch` and `loop` around
  a sync, and of each `break`, `continue` and `ret` that could go past it. No other condition is changed, and a shader
  whose syncs are all outside control flow is not either.
- **A memory barrier alone** (`sync` without the threads) is the same function outside control flow. Inside it,
  where Direct3D lets the threads differ, and in a pixel shader, WGSL has none: it is dropped, with a note.

## The values

The WGSL gives Direct3D 11's results (the Direct3D 11.3 functional specification) wherever WGSL lets it say so:

- Registers are `vec4<u32>`, as the bytecode is typeless; `mov`, `movc` and `swapc` copy bits, except that a source
  with a modifier (`-r0`, `|r0|`) is a float, as Direct3D's compiler means it.
- `min` and `max` of a NaN and a number give the number; `saturate` of a NaN gives 0. NaN is told by its bits,
  because a compiler that takes floats to be numbers may drop `v != v`.
- `ftoi` and `ftou` give 0 for a NaN and the type's ends past them. `udiv` by 0 gives all ones. `ibfe` of width
  0 gives 0.
- A literal that WGSL would evaluate while compiling and refuse (1/0, the root or logarithm of a negative, a result
  past the float range) goes through a function (`_bf`, `_bu`), so it is computed when the shader runs.
- `resinfo` of a level past the last gives zero sizes and the level count. `ld` takes its level from the address's
  `w` for every kind of texture. `sample_l` on a depth texture takes the nearest level.
- `lod` (`CalculateLevelOfDetail`) has no WGSL function. It is worked out from the coordinate's coarse derivatives and
  the texture's size, as the specification does (7.18.11): half the logarithm of the longer of the two squared, a
  cube's on the face the coordinate points at. The first component is kept between 0 and the last level, the second is
  not. The shader cannot see its sampler, so a bias and least and greatest levels are not in it, and an anisotropic
  sampler, which takes a finer level than the longer derivative gives, is taken as a trilinear one. With no
  derivative the second component is -63 (Direct3D's is not defined).
  Against the level `textureSample` takes, 2D, no anisotropy: on an Apple GPU within 0.008 of a level where one
  derivative is 4 times the other and 0.118 where they are equal, on SwiftShader within 0.015; with 16 times
  anisotropy up to 2 levels coarser. A cube's differs by up to 1 level on both, whose own cubes are approximations.
- `resinfo` of an unordered access view gives its size and one level; of a level but the first, zeros and one level.
- `gather4_po` takes six bits of each offset, signed. WGSL's offsets are constants from -8 to 7: any other is added to
  the coordinate, in texels.
- `sample_info` gives the count of samples and three zeros. `sample_pos` gives where a sample lies from its pixel's
  centre: Direct3D's standard places for 4 samples (WebGPU has 1 or 4), zeros for 1 and past the last. Both of a
  texture only, not of the rasterizer.
- A vertex shader without a position (one meant for a geometry or hull shader) gets (2, 2, 2, 1), outside the clip
  volume, as WGSL asks for one. Nothing drawn with it is seen.
- A draw of patches (topologies 33 to 64), which a hull and a domain shader make triangles of, is drawn without them when
  each patch has 3 points and the vertex shader makes the position and everything the pixel shader reads, in the same
  registers: each patch is the triangle it is. The log says so once. Any other is left out, as is one
  with a geometry shader that is none of the [three kinds](#a-geometry-shader-that-makes-triangles). The log names its shader once, and the
  statistics count such draws by themselves.
- `DepthClipEnable` off is WebGPU's `unclippedDepth`, which needs the device's `depth-clip-control`. A device without it
  cuts triangles at the near and far planes, and the log says so once.
- A texel offset on a 1D texture is added to the coordinate (WGSL has no offset there for 1D), in texels of level 0.
- A pixel shader's `SV_Position.w` is clip space's `w` (WebGPU gives `1/w`); `SV_IsFrontFace` is all ones.

What WebGPU does not promise, and the WGSL does not either: results to the last bit (WGSL states each function's
accuracy); NaN, infinities and denormals through arithmetic (a GPU may flush a denormal, or give an infinity where
Direct3D gives a NaN); a comparison with a NaN; `sin` and `cos` far past π; which pair of a quad a coarse derivative
takes; how a level of detail half way between two levels is rounded.

## The same position in two shaders

Direct3D rounds a `mad` as it does a `mul` and an `add`: the product first, then the sum. So two vertex shaders that work
a position out in the same order place a vertex at the same depth to the last bit, however each says it. Games rest on
that: they lay the depth down with one shader and draw where the depth is equal with another. WGSL allows a compiler to
join a multiplication and an addition into one operation, rounded once, and Metal's joins them in one shader and not in
the other. Triangles then stay black.

So the translation rounds the products (`mul`, and the product of a `mad`) that a vertex shader's `SV_Position` comes
from, found back from it through the registers' components. A product's bits go through an exclusive or with a zero that
is worked out from an input (`_p`, `_zero`), which no compiler sees through. The position is `@invariant` too, which
keeps the order of the sums. The products of other outputs are not rounded, but for a pair with a
[geometry shader](#a-geometry-shader-of-points), where all are. A dot product stays WGSL's `dot`: the same in both
shaders, and not the same as three `mad`s.

## The tests before the shader

A pixel shader may ask for the depth and stencil tests before it runs (`[earlydepthstencil]`,
`forceEarlyDepthStencil` in DXBC's `dcl_globalFlags`): a pixel that fails them then writes no buffer and counts
nothing. WGSL has no such attribute: a shader that writes a buffer is tested after it. So the depth test is put into
the shader. It compares the pixel's depth with the depth buffer of its own pass, before everything else, and discards
what fails; the pass binds that depth for reading only, so stencil can still be written. All rests on what WGSL says of
`discard`: from there on the pixel is a helper invocation, and those write no buffer or texture and change no atomic.

It is left as WebGPU does it (tested after the shader), and the log says so once, in these cases:

- The draw writes depth: a pass cannot read a depth buffer that it writes.
- The target has several samples: the shader would have to be run for each.
- The stencil test counts what fails the depth test: a pixel discarded there would not be counted.
- The draw has a depth bias (constant or slope): the fixed test adds it to the depth, and by WebGPU's text the shader is
  given the depth without it. A decal on a wall would be dropped.
- The draw is not clipped at the near and far planes (`DepthClipEnable` false), and the shader was drawn so with 16 other
  ranges of depth. The fixed test holds the depth between the viewport's ends, so the shader is made with them in it.

A stencil test that is not `always` stays after the shader too: no shader can read the pass's stencil while the pass
writes it. The depth test before it still holds.

## A raytracing pipeline

A raytracing pipeline of Direct3D 12 (DXR 1.0) and its shader tables are one compute shader, `main`, of 8 by 8 threads a group
(`web/gpu/rays-join.js`, on the native host: it has ray queries).

- **Its name** is a digest of the pipeline's parts, of the shader each record of the miss and hit tables names, and of the libraries
  (`packedDigest`, `web/gpu/rays-state.js`). The names of values in a library's functions are left out of it: dxcompiler numbers them anew each time it
  runs, and an app may compile its library at each start.
- **How many rays there are** is `c0` of space 8, `@group(0) @binding(800)`: width, height, depth. A thread past them does nothing.
- **`TraceRay` is a function** with a ray query. The hit group's record is what Direct3D says: the instance's number, plus the ray's, plus
  the geometry's times the ray's factor. A record of no shader calls none.
- **A payload is copied** before a hit or miss shader is called and back after it. A shader in the tables whose payload has another
  type is none that ray can call, and is left out of its function.
- **A shader that traces** calls copies made for the next level, as many as the pipeline's greatest depth. A ray past it is not traced.
- **The arguments of the records** (a local root signature's) are the same for all shaders of a dispatch, or the dispatch is skipped and the log
  says so. They are bound as more parameters of the compute root signature.
- **Refused by the translation:** callable shaders, intersection shaders, a structure taken from an array.

## The check

`tools/dxbc-wgsl/diffcheck.mjs` runs each translation in headless Chrome and compares what it computes with a
reference: `tools/dxbc-wgsl/dxbc-ref.mjs`, an interpreter of the bytecode written from the functional specification,
that carries with each value how far a GPU may be from it (WGSL's accuracy) and the events that make it unknowable (a
NaN, an infinity, a denormal, a division by zero, the root of a negative, an index out of range, a value from 2^96
up, where a GPU that reorders float operations may overflow and the instructions in their order do not...).

- Inputs, constant buffers, textures and samplers are random (from a seed), and the inputs include 0, -0, infinities,
  NaN and denormals. An integer that a loop compares is kept between -1 and 7, so that no loop runs for minutes. A
  vertex shader runs in a compute pass. A compute shader runs one group, at a random place, and every word of its
  unordered access views is compared; the reference runs the group's threads in step, first, and does not know a word
  that depends on the order threads come in (what an atomic gives back, a list they append to). Such words are only
  looked for anywhere in the view (the JSON's `sets`). Typed buffers are bound as four words an element to read and
  one word to write: other view formats are not covered. Multisampled textures have 4 samples. A pixel shader is drawn
  twice: a triangle over 8 x 8 pixels (whole quads, for derivatives) and 64 points; the fragment records what it read,
  so the reference runs on the inputs the GPU interpolated, and whether it was discarded is read from the target.
- A value agrees when it is equal, or, where the reference has a bound, within twice the bound and two units in the
  last place: a GPU's compiler may fuse and reorder float operations across instructions, as a Direct3D driver may.
  A value that no float operation rounded, and that met none of the events, must be the same bits, but for a zero's
  sign (and a denormal in an `f32` output, which may become 0).
  A source's `-` or `| |` is a float operation too: SwiftShader on x86 drops the sign of a NaN there, on ARM it does
  not.
  A value after one of the events is counted apart ("differ only after a NaN, an infinity, a denormal or the like");
  `min`, `max`, `saturate`, `ftoi` and `ftou` of a NaN are not such events, as the WGSL promises Direct3D's results
  there. A discard one side made and not the other is counted the same way, by the events its condition came
  after. Any other difference, or a pixel not drawn, fails the check.
- A shader whose run gives no answer in two minutes is a failure, and Chrome is started again (a GPU that runs a
  shader forever stops answering).
- `tests/run.sh dxbcdiff`: our shaders (`fixtures/dxbc/diff.asm`, written by hand in the assembly of
  `tools/dxbc-wgsl/dxbc-asm.mjs`: an indexed blur, clip distances in both stages, shadow taps with offsets, every
  texture kind, the edge values, tables of constants, flow control, derivatives, syncs in control flow) and 300 random ones
  (`tools/dxbc-wgsl/dxbc-gen.mjs`), on SwiftShader. `tests/run.sh dxbcgame`: a game's own shaders (`DXBC_GAME`), on
  the machine's GPU.

Measured on 2026-12-18 (Chrome 159; "after an event" is "differ only after a NaN, an infinity, a denormal or the
like"):

- Ours, 8 written by hand and 300 random: all translated, naga validates all; on SwiftShader 262 agree on every
  value and 46 differ only after an event. With 1,000 random on an Apple GPU (Metal), 994 agree and 12 differ only
  after an event; 2 differ otherwise, both the GPU's (below: the division, and 4 units in the last place).
- BioShock Remastered's `ShaderCache.pcs11` (20,419 containers, 18,460 different: 508 vertex and 17,952 pixel
  shaders): all translated, in 2.3 s in Node (a shader's median 0.11 ms, the longest 9.5 ms), to WGSL and JSON of
  9,849 bytes a shader on average (its DXBC 4,522); naga validates all. On an Apple GPU, 17,834 agree on every value
  (7.6 million compared) and 626 differ only after an event; none otherwise, none failed (24 minutes). On
  SwiftShader, 16,876 agree and 1,584 differ only after an event; none otherwise (107 minutes; one of them is a
  discard whose condition came after a NaN, which the check counted as a failure until it took a discard's events
  as a branch's).

These counts are from before 2026-12-21, when the check began to compare such exact values as bits (it had taken any
two small integers for equal). Again with it: ours and 300 random on SwiftShader, none differs otherwise; 265 agree,
43 differ only after an event, and of 10 nothing could be compared (they were counted as agreeing). BioShock
Remastered's 18,460 on the Apple GPU: 17,865 agree, 595 differ only after an event, none otherwise, none failed. They
were run in 10 parts, so their inputs were not those of the first run.

What the check found that is the GPU's, not the translator's (Chrome 159 on an Apple GPU under Metal; SwiftShader
does as Direct3D does in the first three):

- **Texel offsets** (`sample_aoffimmi`, `sample_c_lz_aoffimmi`) are ignored when the sampler's address mode is
  repeat or mirror-repeat; with clamp they are right. The check samples with clamp on Metal where a shader uses an
  offset. 20 instructions of BioShock Remastered have an offset; which address mode the game gives them is set when
  it runs.
- **Unsigned division** of a constant from `0xfffffff0` up by a value known only when the shader runs gives a wrong
  quotient and remainder (`0xfffffffcu / b` with b = 3 gives 3579139454); `0xffffff00` and below are right. None of
  BioShock Remastered's shaders divides integers.
- **`extractBits`** of a signed value with a count of 0 gives the sign of the bit below the offset instead of 0. The
  translator selects 0 itself.
- **The level of detail** of 1.513 still takes level 1, and 1.516 level 2, with nearest mip filtering; the reference
  leaves a level within 1/32 of a half unknown.
- **Float operations are reordered** across instructions: `(0 * x) * 3e38` gives a NaN, as `0 * (x * 3e38)` would, and
  a sum after a cancellation differs by up to 4 units in the last place depending on how the shader around it is
  compiled.
- A coarse derivative may be taken from either row or column of the quad, and an input's derivative from its plane:
  the reference allows both.

## The pipelines' record

A host's record of the pipelines an app drew and dispatched with, which it can make again before the app asks for them the next
time (`web/gpu/pipelines.js`; [rendering.md](../rendering.md#pipelines)). A recipe can ship one
([recipe.md](recipe.md#shaders)): `shaders/pipelines.txt` in the folder of the app's exe. It is text, in UTF-8:

- The first line is `pisco pipelines 1`.
- Then a line a pipeline: `<frames> <first> <key>`. `frames` is how many frames drew with it (summed over the runs
  the record was kept for), `first` the first of them, and `key` the pipeline as WebGPU's `GPURenderPipelineDescriptor`
  in JSON, on one line, with each stage's `module` given by its shader's name: the digest of its translation
  (`<digest>.wgsl`), then `|g=<how>` when it has a geometry shader that makes triangles and reads its vertices itself
  ([above](#a-geometry-shader-that-makes-triangles)): the topology's number, `h` for 16-bit indices or `w` for 32-bit ones,
  and for each input `,<location>:<slot>:<offset>:<DXGI format>:<stride>:<v, or the instances an element is for>`; `|p=<location>:<component>` when a pixel shader reads the
  number its geometry shader gives the primitive ([above](#the-number-of-a-primitive)); `|b` when its buffers' views may start anywhere
  ([above](#structured-and-raw-buffers-that-start-anywhere)), `|s` when its bindings were moved up by 500 (a pixel shader whose root signature gives the
  stages parameters of their own), `|a=<register>=<register>,...` when registers of its textures were read through
  another's (more sampled textures than a stage takes), `|e=<comparison>` when the depth test was put into it, with
  `:<near>:<far>` after it where the depth is held between other ends than 0 and 1 ([above](#the-tests-before-the-shader)),
  `|f=<register>=<format>,...` when a storage texture it writes has another format than declared,
  `|o=<target>:<f, u or i>,...` when an output is another kind of number than its target
  ([above](#the-outputs-of-a-pixel-shader)), `|i=<location>,...` when it reads inputs that its vertex shader does not give
  ([above](#an-input-the-vertex-shader-does-not-give)), `|m=<location>:<mode>,...` when a vertex shader's outputs are
  interpolated as its pixel shader says ([above](#how-an-input-is-interpolated)): `p` in perspective, `l` linear, `f`
  flat, then `c` for the centroid or `s` for each sample, `-` for an output left out; `|l` when a vertex shader chooses the target's layer
  ([above](#a-layer-of-the-target)), `|l=<layers>:<location>`, and `:<targets>` after it in a pixel shader, in a pipeline
  that draws several layers a pass (the same place); `|t`, or `|t=<location>` when the pixel shader reads its position, in
  its place in a pipeline that draws depth alone over a strip of the layers (the same place), and `|c=<register>,...` when constant buffers of its are read as
  storage buffers, in a vertex shader too ([rendering.md](../rendering.md#constants)). The order is `b`, `n`, `g`, `p`, `a`, `f`, `e`,
  `o`, `i`, `m`, `l` or `t`, `c`, `s`.
  A pixel shader's has `|n=<name>,...` where a compute shader's has it (below).
- A compute pipeline's `key` is its `GPUComputePipelineDescriptor`, `compute` where a draw's has `vertex`, and its frames
  are those that dispatched with it. Its shader's name has `|b` and `|f=` as above, and between them
  `|n=<name>,...` when it writes to typed buffers through views of elements smaller than a word: the buffers' names. A
  host that makes no compute pipelines ahead skips such a line.
- The lines are most used first, then first met first. A host keeps at most 16,384. In a record of several runs,
  `first` is the lowest any of them had. A host that makes the pipelines ahead may take them in any order; the page
  makes those met first first (`first`).

It holds no shader and nothing of the app but its shaders' digests and the state its draws were made with (formats,
blending, depth, the vertex layout). A host must skip a line it cannot read, and a pipeline whose shaders it does not
have.

### Direct3D 9's record

The same file for an app that draws with Direct3D 9, whose shaders are mostly the runtime's own (the fixed function's,
written from a key): the runtime reads it at the app's first pass and makes the pipelines, not the host
(`rt/windows-x86/d3d9_gpu.c`). It is text:

- The first line is `pisco d3d9 pipelines 1`, then the sizes in bytes of the four keys below, as the runtime that wrote
  it has them (`FfpVertexKey`, `FfpFragmentKey`, `SmLinkKey`, `PipelineKey`). A runtime that has others leaves the
  record out, and says so in its log: it is written again by a run.
- Then a line a shader stage: `v <key>` or `f <key>`, the fixed function's vertex or pixel stage; or `s <hash> <count>
  <link>`, a shader of the app's: the FNV-1a (64 bits, its lowest bit set) of its bytecode, the bytecode's length in
  words, and what links it to the state. A key is its bytes in hex without the zeros at its end, `-` when all are zero.
- Then a line a pipeline: `p <vertex> <pixel> <key>`, the places of its two stages among the lines before (from 0), and
  the rest of its state, from `PipelineKey`'s `color_format` on.

A pipeline with a shader of the app's is made when the app creates that shader. `SW_D3D9_PIPELINES=1` logs a run's
record as it ends, and `node tools/d3d9-record.mjs <log>... > pipelines.txt` makes one record of the logs of many runs.

The page does not read this form, and the runtime does not read the page's. A recipe ships the one that its base
and libraries read, and a builder refuses a form that nothing of the app reads ([recipe.md](recipe.md#shaders)).
