/* The rewriting of a shader's discards into one at the end of the fragment stage (render/gpu/zr_wgsl_drop.h). That the
 * rewritten programs draw the same is for the tests that draw, run with ZOHAR_DROP_AT_END=1. */
#include "zr_wgsl_drop.h"

#include "ztest.h"

#include <algorithm>
#include <string>

extern const char zr_gpu_shader_draw[], zr_gpu_shader_lighting[], zr_gpu_shader_bounce[], zr_gpu_shader_contact[],
    zr_gpu_shader_picture[], zr_gpu_shader_reflect[], zr_gpu_shader_shadow[], zr_gpu_shader_shadow_receiver[],
    zr_gpu_shader_present[];

namespace {

std::string at_end(const std::string &source, const std::string &guard = "") {
    std::string problem;
    const std::string out = zr_wgsl_drop::at_end(source, guard, &problem);
    ZTEST_CHECK(problem.empty());
    return out;
}

int count(const std::string &s, const std::string &what) {
    int n = 0;
    for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + what.size()))
        n++;
    return n;
}

void test_nothing_to_do() {
    const std::string source = "@fragment\nfn fs(in: V) -> @location(0) vec4f { return in.color; }\n";
    ZTEST_CHECK(at_end(source) == source);
    /* A discard that is only spoken of. */
    const std::string comment = "// here a discard; was\n/* and /* one more */ discard; here */\n" + source;
    ZTEST_CHECK(at_end(comment) == comment);
}

void test_functions() {
    const std::string source = "override DISCARDS: bool = true;\n"
                               "struct V { @builtin(position) p: vec4f, @location(0) c: vec4f, }\n"
                               "fn test(a: f32) { if (a < 0.5) { discard; } } // a discard;\n"
                               "fn color(in: V) -> vec4f { test(in.c.a); return in.c; }\n"
                               "fn retest(a: f32) -> f32 { return a; }\n"
                               "@fragment\nfn fs_main(in: V) -> @location(0) vec4f { return color(in); }\n"
                               "@fragment fn fs_plain(in: V) -> @location(0) vec4f { return in.c * retest(1.0); }\n"
                               "@vertex\nfn vs(@location(0) p: vec4f) -> @builtin(position) vec4f { return p; }\n";
    const std::string out = at_end(source, "DISCARDS");
    /* One discard is left, in the stage that can reach one. */
    ZTEST_CHECK_EQ(count(out, "        discard;\n"), 1);
    ZTEST_CHECK_EQ(count(out, "dropped = true;"), 1);
    ZTEST_CHECK_EQ(count(out, "// a discard;"), 1);
    ZTEST_CHECK_EQ(count(out, "var<private> dropped: bool = false;"), 1);
    ZTEST_CHECK_EQ(count(out, "@fragment"), 2);
    ZTEST_CHECK_EQ(count(out, "fn fs_main_kept(in: V) -> vec4f {"), 1);
    ZTEST_CHECK_EQ(count(out, "@fragment\nfn fs_main(in: V) -> @location(0) vec4f {\n    let kept = fs_main_kept(in);\n"
                              "    if (DISCARDS && dropped) {\n        discard;\n    }\n    return kept;\n}\n"),
                   1);
    /* The others are as they were: the depth test may run before them. */
    ZTEST_CHECK_EQ(count(out, "@fragment fn fs_plain(in: V) -> @location(0) vec4f { return in.c * retest(1.0); }\n"), 1);
    ZTEST_CHECK_EQ(count(out, "@vertex\nfn vs(@location(0) p: vec4f) -> @builtin(position) vec4f { return p; }\n"), 1);
    /* Without that override in the source there is nothing to ask. */
    ZTEST_CHECK_EQ(count(at_end(source, "OTHER"), "    if (dropped) {\n"), 1);
}

void test_forms() {
    /* A stage without a result, one with several parameters, a name inside another. */
    const std::string out = at_end("fn a() { discard; }\nfn aa() { }\n"
                                   "@fragment\nfn none(in: V) {\n    a();\n}\n"
                                   "@fragment\nfn two(@builtin(position) p: vec4f, @location(1) @interpolate(flat, either) k: u32)\n"
                                   "    -> @builtin(frag_depth) f32 {\n    a();\n    return p.x;\n}\n"
                                   "@fragment\nfn other(in: V) -> Outputs { aa(); var o: Outputs; return o; }\n"
                                   "@fragment\nfn own(in: V) -> Outputs { var o: Outputs; discard; return o; }\n");
    ZTEST_CHECK_EQ(count(out, "fn none_kept(in: V) {"), 1);
    ZTEST_CHECK_EQ(count(out, "@fragment\nfn none(in: V) {\n    none_kept(in);\n    if (dropped) {\n        discard;\n    }\n}\n"), 1);
    ZTEST_CHECK_EQ(count(out, "fn two_kept(p: vec4f, k: u32) -> f32 {"), 1);
    ZTEST_CHECK_EQ(count(out, "fn two(@builtin(position) p: vec4f, @location(1) @interpolate(flat, either) k: u32) -> "
                              "@builtin(frag_depth) f32 {\n    let kept = two_kept(p, k);\n"),
                   1);
    ZTEST_CHECK_EQ(count(out, "other_kept"), 0);
    ZTEST_CHECK_EQ(count(out, "fn own_kept(in: V) -> Outputs { var o: Outputs; dropped = true; return Outputs(); return o; }"), 1);
    /* The stage ends at its own discard, a function goes on. */
    ZTEST_CHECK_EQ(count(out, "fn a() { dropped = true; }"), 1);
    ZTEST_CHECK_EQ(count(out, "        discard;\n"), 3);
}

void test_not_read() {
    std::string problem;
    const std::string broken = "fn a( { discard; }\n";
    ZTEST_CHECK(zr_wgsl_drop::at_end(broken, "", &problem) == broken);
    ZTEST_CHECK(!problem.empty());
}

std::string without_comments(const std::string &s) {
    std::string out;
    for (size_t at = 0; at < s.size();) {
        const size_t line = s.find("//", at), block = s.find("/*", at), next = std::min(line, block);
        out += s.substr(at, next == std::string::npos ? next : next - at);
        if (next == std::string::npos)
            break;
        at = next == line ? s.find('\n', next) : s.find("*/", next) + 2;
        if (at == std::string::npos)
            break;
    }
    return out;
}

/* The program's own shaders, all of which this has to read: a form it cannot read would stop those phones. */
void test_the_programs_shaders() {
    int changed = 0;
    for (const char *text : {zr_gpu_shader_draw, zr_gpu_shader_lighting, zr_gpu_shader_bounce, zr_gpu_shader_contact,
                             zr_gpu_shader_picture, zr_gpu_shader_reflect, zr_gpu_shader_shadow, zr_gpu_shader_shadow_receiver,
                             zr_gpu_shader_present}) {
        const std::string source = text, out = at_end(source, "DISCARDS");
        const int drops = count(without_comments(source), "discard;");
        /* A file without a stage of its own, whose functions another one calls, only gets the notes. */
        ZTEST_CHECK_EQ(count(without_comments(out), "dropped = true;"), drops);
        if (drops == 0)
            ZTEST_CHECK(out == source);
        else
            changed++;
    }
    ZTEST_CHECK(changed >= 4);
}

} // namespace

int main(void) {
    test_the_programs_shaders();
    test_nothing_to_do();
    test_functions();
    test_forms();
    test_not_read();
    ZTEST_END();
}
