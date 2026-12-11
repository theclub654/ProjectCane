#!/usr/bin/env python3
"""Converts the desktop GLSL 4.30 shaders in Sly1-Release/ to GLSL ES 3.00.

Output goes to Sly1-Release/es/ and is embedded by CMake like the originals; the
iOS build (CANE_GFX_BACKEND=GLES3) loads the "es/" versions instead.

What changes (OpenGL ES 3.0 has none of these desktop features):

  * #version 300 es plus default precisions.
  * No layout(binding=) on uniform blocks (the C++ side binds them by name).
  * No layout(location=) on varyings (matched by name instead).
  * No struct varyings: MATERIAL is passed as three separate varyings.
  * No shader storage buffers. Each SSBO becomes an integer data texture
    (RGBA32I, 1024 texels wide, bit-exact copy of the std430 buffer) read with
    texelFetch; the C++ side (platform/gfx/gles_compat) mirrors every SSBO call
    into such a texture. Binding slot N is sampler "ssboTexN".
  * The shader-written lighting cache (CACHEDLIGHTING) is dropped: the baked
    ("Baked") path recomputes the static light instead of reading the cache.

Run:  python3 tools/es_shaders/convert.py
"""
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
SRC = os.path.join(ROOT, "Sly1-Release")
DST = os.path.join(SRC, "es")

PRELUDE = """#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;
precision highp isampler2D;
precision highp sampler2DArray;
"""

# GLSL helpers, emitted once per shader that uses any SSBO texture.
HELPERS = """
// ---- SSBO emulation: storage blocks held in RGBA32I data textures ------------
ivec4 SsboTexel(isampler2D t, int i)
{
    return texelFetch(t, ivec2(i & 1023, i >> 10), 0);
}
int SsboInt(isampler2D t, int i)
{
    ivec4 v = SsboTexel(t, i >> 2);
    int c = i & 3;
    return c == 0 ? v.x : (c == 1 ? v.y : (c == 2 ? v.z : v.w));
}
float SsboFloat(isampler2D t, int i)
{
    return intBitsToFloat(SsboInt(t, i));
}
vec4 SsboVec4(isampler2D t, int texel)
{
    return intBitsToFloat(SsboTexel(t, texel));
}
mat4 SsboMat4(isampler2D t, int texel)
{
    return mat4(SsboVec4(t, texel), SsboVec4(t, texel + 1),
                SsboVec4(t, texel + 2), SsboVec4(t, texel + 3));
}
int SsboTexelCount(isampler2D t)
{
    ivec2 s = textureSize(t, 0);
    return s.x * s.y;
}
"""

LIGHT_LOADER = """
LIGHT LoadLightAt(isampler2D t, int base)
{
    LIGHT L;
    ivec4 h = SsboTexel(t, base);
    L.lightk = h.x;
    L.fExcludeDynamicObjects = h.y;
    L.fActive = h.z;
    L.fDynamic = h.w;
    L.pos = SsboVec4(t, base + 1);
    L.dir = SsboVec4(t, base + 2);
    L.color = SsboVec4(t, base + 3);
    vec4 k = SsboVec4(t, base + 4);
    L.constant = k.x;
    L.invDst = k.y;
    L.pad4 = k.z;
    L.dst = k.w;
    L.ru = SsboVec4(t, base + 5);
    L.du = SsboVec4(t, base + 6);
    L.matFrustrum = SsboMat4(t, base + 7);
    L.falloffScale = SsboVec4(t, base + 11);
    L.falloffBias = SsboVec4(t, base + 12);
    return L;
}
"""

SHADOW_LOADER = """
SHADOW LoadShadowAt(isampler2D t, int base)
{
    SHADOW S;
    S.matWorldToUv = SsboMat4(t, base);
    S.matClipToUv = SsboMat4(t, base + 4);
    S.rgba = SsboVec4(t, base + 8);
    vec4 w = SsboVec4(t, base + 9);
    S.wMin = w.x;
    S.wMax = w.y;
    S.gReserved = w.z;
    S.wFadeMin = w.w;
    ivec4 s = SsboTexel(t, base + 10);
    S.textureSlot = s.x;
    S.clampS = s.y;
    S.clampT = s.z;
    S.padTexture2 = s.w;
    S.posEffect = SsboVec4(t, base + 11);
    vec4 e = SsboVec4(t, base + 12);
    S.sRadiusEffect = e.x;
    ivec4 f = SsboTexel(t, base + 12);
    S.fDynamic = f.y;
    S.shdk = f.z;
    S._pad1 = f.w;
    S.normalCast = SsboVec4(t, base + 13);
    return S;
}
"""

CELPOINT_LOADER = """
CELPOINT LoadCelPointAt(isampler2D t, int base)
{
    CELPOINT P;
    P.position = SsboVec4(t, base);
    P.boneIndices = uvec4(SsboTexel(t, base + 1));
    P.boneWeights = SsboVec4(t, base + 2);
    return P;
}
"""

LIGHT_TEXELS = 13   # 208 bytes
SHADOW_TEXELS = 14  # 224 bytes
CELPOINT_TEXELS = 3  # 48 bytes


def read(name):
    with open(os.path.join(SRC, name), "rb") as f:
        data = f.read()
    if data.startswith(b"\xef\xbb\xbf"):
        data = data[3:]
    return data.decode("utf-8").replace("\r\n", "\n")


def replace_once(text, old, new, what):
    if old not in text:
        raise SystemExit("convert.py: pattern not found for %s:\n%s" % (what, old))
    return text.replace(old, new, 1)


def drop_block(text, header_regex, what):
    """Removes `layout(...) ... buffer NAME { ... };` matching header_regex."""
    m = re.search(header_regex + r"\s*\{.*?\};\n?", text, re.S)
    if not m:
        raise SystemExit("convert.py: SSBO block not found: %s" % what)
    return text[:m.start()] + text[m.end():]


def sampler_decl(slots):
    return "".join("uniform isampler2D ssboTex%d;\n" % s for s in sorted(slots))


def common_fixups(text):
    # Version/precision.
    text = re.sub(r"#version\s+430\s+core\s*\n", PRELUDE, text, count=1)
    # Uniform block bindings are assigned from C++ by block name.
    text = re.sub(r"layout\(std140,\s*binding\s*=\s*\d+\)", "layout(std140)", text)
    return text


def strip_varying_locations(text, vertex):
    if vertex:
        return re.sub(r"layout\s*\(\s*location\s*=\s*\d+\s*\)\s*((?:flat\s+)?out\b)", r"\1", text)
    return re.sub(r"layout\s*\(\s*location\s*=\s*\d+\s*\)\s*((?:flat\s+)?in\b)", r"\1", text)


def inject_after_prelude(text, extra):
    marker = "precision highp sampler2DArray;\n"
    return replace_once(text, marker, marker + extra, "prelude injection")


def ssbo_array(text, name, slot, index_fn):
    """name[X] -> SsboXxx; handled by caller through a callback returning text."""
    pattern = re.compile(r"\b%s\[([^\]\[]+)\]" % re.escape(name))
    return pattern.sub(lambda m: index_fn(m.group(1).strip()), text)


def convert_glob_vert():
    t = read("glob.vert")
    t = common_fixups(t)
    t = strip_varying_locations(t, vertex=True)

    # --- varying struct -> separate varyings
    t = replace_once(t, "out MATERIAL material;", "MATERIAL material;", "material varying")
    t = replace_once(t, "MATERIAL material;",
                     "MATERIAL material;\nout float matAmbient;\nout vec4 matMidtone;\nout vec4 matLight;",
                     "material globals")
    t = replace_once(t, "    gl_Position = cm.matWorldToClip * worldPos;\n}",
                     "    matAmbient = material.ambient;\n    matMidtone = material.midtone;\n"
                     "    matLight = material.light;\n    gl_Position = cm.matWorldToClip * worldPos;\n}",
                     "material copy-out")

    # --- SSBO block declarations
    t = drop_block(t, r"layout\(std430,\s*binding\s*=\s*2\)\s*readonly\s+buffer\s+LIGHTBLK", "LIGHTBLK")
    t = drop_block(t, r"layout\(std430,\s*binding\s*=\s*3\)\s*readonly\s+buffer\s+ACTIVELIGHTS", "ACTIVELIGHTS")
    t = drop_block(t, r"layout\(std430,\s*binding\s*=\s*4\)\s*readonly\s+buffer\s+SHADOWBLK", "SHADOWBLK")
    t = drop_block(t, r"layout\(std430,\s*binding\s*=\s*5\)\s*readonly\s+buffer\s+ACTIVESHADOWS", "ACTIVESHADOWS")
    t = drop_block(t, r"layout\(std430,\s*binding\s*=\s*6\)\s*readonly\s+buffer\s+WARPSTATE", "WARPSTATE")
    t = drop_block(t, r"layout\(std430,\s*binding\s*=\s*7\)\s*buffer\s+CACHEDLIGHTING", "CACHEDLIGHTING")
    t = drop_block(t, r"layout\(std430,\s*binding\s*=\s*9\)\s*readonly\s+buffer\s+BONEBLK", "BONEBLK")
    t = drop_block(t, r"layout\(std430,\s*binding\s*=\s*10\)\s*readonly\s+buffer\s+POSEPOSBLK", "POSEPOSBLK")
    t = drop_block(t, r"layout\(std430,\s*binding\s*=\s*11\)\s*readonly\s+buffer\s+POSENORMALBLK", "POSENORMALBLK")
    t = drop_block(t, r"layout\(std430,\s*binding\s*=\s*14\)\s*readonly\s+buffer\s+POSEWEIGHTBLK", "POSEWEIGHTBLK")
    t = drop_block(t, r"layout\(std430,\s*binding\s*=\s*13\)\s*readonly\s+buffer\s+TVLIGHTBLK", "TVLIGHTBLK")

    slots = {2, 3, 4, 5, 6, 9, 10, 11, 13, 14}
    decl = sampler_decl(slots)

    # scalar members -> macros over the textures
    decl += ("#define numLights SsboInt(ssboTex2, 0)\n"
             "#define numStaticLights SsboInt(ssboTex3, 0)\n"
             "#define numDynamicLights SsboInt(ssboTex3, 257)\n"
             "#define numLevelShadows SsboInt(ssboTex4, 0)\n"
             "#define numActiveShadows SsboInt(ssboTex5, 0)\n")
    decl += HELPERS
    # LIGHT/SHADOW structs are declared before; loaders go after the struct definitions.
    t = replace_once(t, "struct MATERIAL", "@@LOADERS@@\nstruct MATERIAL", "loader anchor")
    # struct MATERIAL follows SHADOW; the loaders need LIGHT and SHADOW only.
    t = t.replace("@@LOADERS@@\n", decl + LIGHT_LOADER + SHADOW_LOADER + "\n", 1)

    # light field accesses lights[X].field
    light_int_fields = {"lightk": 0, "fExcludeDynamicObjects": 1, "fActive": 2, "fDynamic": 3}
    light_vec_fields = {"pos": 1, "dir": 2, "color": 3, "ru": 5, "du": 6}

    def light_field(m):
        index, field = m.group(1).strip(), m.group(2)
        base = "(1 + (%s) * %d)" % (index, LIGHT_TEXELS)
        if field in light_int_fields:
            return "SsboInt(ssboTex2, 4 * %s + %d)" % (base, light_int_fields[field])
        if field in light_vec_fields:
            return "SsboVec4(ssboTex2, %s + %d)" % (base, light_vec_fields[field])
        raise SystemExit("convert.py: unexpected lights[].%s" % field)

    t = re.sub(r"\blights\[([^\]\[]+)\]\.(\w+)", light_field, t)
    t = re.sub(r"\blights\[([^\]\[]+)\]",
               lambda m: "LoadLightAt(ssboTex2, 1 + (%s) * %d)" % (m.group(1).strip(), LIGHT_TEXELS), t)
    t = t.replace("lights.length()", "((SsboTexelCount(ssboTex2) - 1) / %d)" % LIGHT_TEXELS)

    t = ssbo_array(t, "staticLightIndices", 3, lambda x: "SsboInt(ssboTex3, 1 + (%s))" % x)
    t = ssbo_array(t, "dynamicLightIndices", 3, lambda x: "SsboInt(ssboTex3, 258 + (%s))" % x)
    t = ssbo_array(t, "shadowIndices", 5, lambda x: "SsboInt(ssboTex5, 1 + (%s))" % x)
    t = ssbo_array(t, "shadows", 4, lambda x: "LoadShadowAt(ssboTex4, 1 + (%s) * %d)" % (x, SHADOW_TEXELS))
    t = t.replace("shadows.length()", "((SsboTexelCount(ssboTex4) - 1) / %d)" % SHADOW_TEXELS)
    t = ssbo_array(t, "warpState", 6, lambda x: "SsboVec4(ssboTex6, %s)" % x)
    t = t.replace("warpState.length()", "SsboTexelCount(ssboTex6)")
    t = ssbo_array(t, "boneMatrices", 9, lambda x: "SsboMat4(ssboTex9, 4 * int(%s))" % x)
    t = t.replace("boneMatrices.length()", "(SsboTexelCount(ssboTex9) / 4)")
    t = ssbo_array(t, "poseDpos", 10, lambda x: "SsboVec4(ssboTex10, %s)" % x)
    t = t.replace("poseDpos.length()", "SsboTexelCount(ssboTex10)")
    t = ssbo_array(t, "poseDnormal", 11, lambda x: "SsboVec4(ssboTex11, %s)" % x)
    t = t.replace("poseDnormal.length()", "SsboTexelCount(ssboTex11)")
    t = ssbo_array(t, "poseWeights", 14, lambda x: "SsboFloat(ssboTex14, %s)" % x)
    t = t.replace("poseWeights.length()", "SsboTexelCount(ssboTex14) * 4")
    t = ssbo_array(t, "tvLights", 13,
                   lambda x: "LoadLightAt(ssboTex13, (%s) * %d)" % (x, LIGHT_TEXELS))
    t = t.replace("tvLights.length()", "(SsboTexelCount(ssboTex13) / %d)" % LIGHT_TEXELS)

    # --- lighting cache: recompute instead of reading/writing a buffer
    start = t.index("void CacheWriteMaterial()\n{")
    end = t.index("void ProcessGlobLighting()\n{")
    t = (t[:start] +
         "// ES 3.0 has no shader-written buffers, so the baked-light cache is not used.\n"
         "// A baked vertex recomputes its static light on the fly instead.\n"
         "void CacheWriteMaterial()\n{\n}\n\n"
         "void CacheReadMaterial()\n{\n"
         "    InitGlobLighting();\n    ApplyStaticLightsRelight();\n    ProcessGlobLighting();\n}\n\n" +
         t[end:])

    # --- gl_VertexID: base-vertex draws are emulated on ES, so the C++ side passes
    # the base vertex in a uniform to keep the desktop meaning of gl_VertexID.
    t = t.replace("gl_VertexID", "(gl_VertexID + cane_baseVertex)")
    t = inject_after_prelude(t, "uniform int cane_baseVertex;\n")
    return t


def convert_glob_frag():
    t = read("glob.frag")
    t = common_fixups(t)
    t = strip_varying_locations(t, vertex=False)
    t = drop_block(t, r"layout\(std430,\s*binding\s*=\s*4\)\s*readonly\s+buffer\s+SHADOWBLK", "SHADOWBLK(frag)")

    t = replace_once(t, "layout(location = 4) in MATERIAL material;",
                     "in float matAmbient;\nin vec4 matMidtone;\nin vec4 matLight;\nMATERIAL material;",
                     "material varying (frag)") if "layout(location = 4) in MATERIAL material;" in t else t
    if "in MATERIAL material;" in t:
        t = replace_once(t, "in MATERIAL material;",
                         "in float matAmbient;\nin vec4 matMidtone;\nin vec4 matLight;\nMATERIAL material;",
                         "material varying (frag)")
    t = replace_once(t, "void main()\n{\n",
                     "void main()\n{\n    material = MATERIAL(matAmbient, matMidtone, matLight);\n", "frag main")

    decl = sampler_decl({4}) + "#define numLevelShadows SsboInt(ssboTex4, 0)\n" + HELPERS + SHADOW_LOADER
    t = replace_once(t, "struct MATERIAL", "@@LOADERS@@\nstruct MATERIAL", "loader anchor (frag)")
    t = t.replace("@@LOADERS@@\n", decl + "\n", 1)
    t = ssbo_array(t, "shadows", 4, lambda x: "LoadShadowAt(ssboTex4, 1 + (%s) * %d)" % (x, SHADOW_TEXELS))
    t = t.replace("shadows.length()", "((SsboTexelCount(ssboTex4) - 1) / %d)" % SHADOW_TEXELS)
    return t


def convert_celborder_vert():
    t = read("celborder.vert")
    t = common_fixups(t)
    t = strip_varying_locations(t, vertex=True)
    t = drop_block(t, r"layout\(std430,\s*binding\s*=\s*8\)\s*readonly\s+buffer\s+EDGEBUFFER", "EDGEBUFFER")
    t = drop_block(t, r"layout\(std430,\s*binding\s*=\s*9\)\s*readonly\s+buffer\s+BONEBLK", "BONEBLK(cel)")
    t = drop_block(t, r"layout\(std430,\s*binding\s*=\s*12\)\s*readonly\s+buffer\s+EDGEPOSEPOSBLK", "EDGEPOSEPOSBLK")
    t = drop_block(t, r"layout\(std430,\s*binding\s*=\s*14\)\s*readonly\s+buffer\s+POSEWEIGHTBLK", "POSEWEIGHTBLK(cel)")
    decl = sampler_decl({8, 9, 12, 14}) + HELPERS
    t = replace_once(t, "uniform int fSkin;", decl + CELPOINT_LOADER + "\nuniform int fSkin;", "cel loaders")
    t = ssbo_array(t, "edgePoints", 8, lambda x: "LoadCelPointAt(ssboTex8, (%s) * %d)" % (x, CELPOINT_TEXELS))
    t = t.replace("edgePoints.length()", "(SsboTexelCount(ssboTex8) / %d)" % CELPOINT_TEXELS)
    t = ssbo_array(t, "edgePoseDpos", 12, lambda x: "SsboVec4(ssboTex12, %s)" % x)
    t = t.replace("edgePoseDpos.length()", "SsboTexelCount(ssboTex12)")
    t = ssbo_array(t, "boneMatrices", 9, lambda x: "SsboMat4(ssboTex9, 4 * int(%s))" % x)
    t = t.replace("boneMatrices.length()", "(SsboTexelCount(ssboTex9) / 4)")
    t = ssbo_array(t, "poseWeights", 14, lambda x: "SsboFloat(ssboTex14, %s)" % x)
    t = t.replace("poseWeights.length()", "SsboTexelCount(ssboTex14) * 4")
    return t


def convert_dysh_vert():
    t = read("dysh.vert")
    t = common_fixups(t)
    t = strip_varying_locations(t, vertex=True)
    t = drop_block(t, r"layout\(std430,\s*binding\s*=\s*9\)\s*readonly\s+buffer\s+BONEBLK", "BONEBLK(dysh)")
    t = replace_once(t, "uniform int fSkin;", "uniform int fSkin;\n" + sampler_decl({9}) + HELPERS, "dysh loaders")
    t = ssbo_array(t, "boneMatrices", 9, lambda x: "SsboMat4(ssboTex9, 4 * int(%s))" % x)
    t = t.replace("boneMatrices.length()", "(SsboTexelCount(ssboTex9) / 4)")
    return t


def convert_simple(name, vertex):
    t = read(name)
    t = common_fixups(t)
    if name.endswith(".vert"):
        t = strip_varying_locations(t, vertex=True)
    else:
        t = strip_varying_locations(t, vertex=False)
    return t


def main():
    os.makedirs(DST, exist_ok=True)
    outputs = {
        "glob.vert": convert_glob_vert(),
        "glob.frag": convert_glob_frag(),
        "celborder.vert": convert_celborder_vert(),
        "dysh.vert": convert_dysh_vert(),
    }
    for name in ["screen.vert", "screen.frag", "blot.vert", "blot.frag", "geom.vert", "geom.frag",
                 "dysh.frag", "blip.vert", "blip.frag", "celborder.frag"]:
        outputs[name] = convert_simple(name, name.endswith(".vert"))

    for name, text in outputs.items():
        for banned in ("#version 430", "binding =", "std430", "buffer "):
            if banned in text:
                raise SystemExit("convert.py: %s still contains %r" % (name, banned))
        header = "// GENERATED by tools/es_shaders/convert.py from %s. Do not edit; edit the original and re-run.\n" % name
        # keep #version on the first line: put the banner after the prelude's first line.
        lines = text.split("\n", 1)
        with open(os.path.join(DST, name), "w", newline="\n") as f:
            f.write(lines[0] + "\n" + header + lines[1])
    print("wrote %d ES shaders to %s" % (len(outputs), DST))


if __name__ == "__main__":
    main()
