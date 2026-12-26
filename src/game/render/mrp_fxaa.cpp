// orig: (host) Options > Display > Anti-Aliasing: FXAA over the frame's 3D (see mrp_fxaa.h)
#include <game/render/mrp_fxaa.h>

#include <profiler/host_profiler.h>
#include <rac/look/glsl.h>
#include <runtime/vk/vk_context.h>
#include <runtime/vk/vk_shaders.h>

#include <glad/glad.h>

#include <cstdio>
#include <string>

namespace rac1 {
namespace {
// the 3D's picture copied, then drawn back over itself smoothed: rac::look's body (the engine's, R&C 2's filter) after each
// backend's head (Vulkan's: tools/gen_vk_shaders.py)
constexpr const char* kVs = R"(#version 460 core
out vec2 vUv;
void main() {
    vec2 p = vec2((gl_VertexID & 1) * 4.0 - 1.0, (gl_VertexID & 2) * 2.0 - 1.0);
    vUv = p * 0.5 + 0.5;
    gl_Position = vec4(p, 0.0, 1.0);
}
)";
constexpr const char* kHead = R"(#version 460 core
in vec2 vUv;
uniform sampler2D uColor;
uniform vec2 uTexel;
out vec4 FragColor;
)";
constexpr const char* kMain = R"(
void main() { FragColor = vec4(rac_look_fxaa(vUv, uTexel), 1.0); }
)";

struct {
    GLuint prog = 0, vao = 0, fbo = 0, tex = 0;
    GLint u_texel = -1;
    bool failed = false;
    int w = 0, h = 0;
} g_gl;

GLuint compile(GLenum type, const char* src) {
    const GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (ok == 0) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        std::fprintf(stderr, "[fxaa] shader: %s\n", log);
    }
    return s;
}

bool gl_ready() {
    if (g_gl.prog != 0) return true;
    if (g_gl.failed) return false;
    const std::string fs = std::string(kHead) + rac::look::glsl::kFxaaBody + kMain;
    const GLuint p = glCreateProgram(), v = compile(GL_VERTEX_SHADER, kVs), f = compile(GL_FRAGMENT_SHADER, fs.c_str());
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (ok == 0) {
        std::fprintf(stderr, "[fxaa] link failed: Anti-Aliasing off\n");
        glDeleteProgram(p);
        g_gl.failed = true;
        return false;
    }
    g_gl.prog = p;
    g_gl.u_texel = glGetUniformLocation(p, "uTexel");
    glGenVertexArrays(1, &g_gl.vao);
    glGenFramebuffers(1, &g_gl.fbo);
    glGenTextures(1, &g_gl.tex);
    rac1::prof::gl_track_n(rac1::prof::kGlTexture, 1, &g_gl.tex, "Anti-Aliasing: the 3D's copy");
    return true;
}

void gl_pass(const rac1::gs::Viewport& v) {
    GLint draw_fb = 0, read_fb = 0, prog = 0, vao = 0, active = 0, tex = 0, sampler = 0, vp[4] = {};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_fb);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_fb);
    glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    glGetIntegerv(GL_VIEWPORT, vp);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex);
    glGetIntegerv(GL_SAMPLER_BINDING, &sampler);
    GLboolean mask[4];
    glGetBooleanv(GL_COLOR_WRITEMASK, mask);
    constexpr GLenum kOff[] = {GL_BLEND, GL_DEPTH_TEST, GL_STENCIL_TEST, GL_SCISSOR_TEST, GL_CULL_FACE};
    GLboolean was[5];
    for (int i = 0; i < 5; ++i) {
        was[i] = glIsEnabled(kOff[i]);
        glDisable(kOff[i]);
    }

    if (gl_ready()) {
        glBindTexture(GL_TEXTURE_2D, g_gl.tex);
        glBindSampler(0, 0);
        if (g_gl.w != v.w || g_gl.h != v.h) {
            g_gl.w = v.w;
            g_gl.h = v.h;
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, v.w, v.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_gl.fbo);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_gl.tex, 0);
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(draw_fb));
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_gl.fbo);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glBlitFramebuffer(v.x, v.y, v.x + v.w, v.y + v.h, 0, 0, v.w, v.h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(draw_fb));
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);  // (the alpha is the game's)
        glViewport(v.x, v.y, v.w, v.h);
        glUseProgram(g_gl.prog);
        glUniform2f(g_gl.u_texel, 1.0f / static_cast<float>(v.w), 1.0f / static_cast<float>(v.h));
        glBindVertexArray(g_gl.vao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(read_fb));
    for (int i = 0; i < 5; ++i)
        if (was[i] != 0) glEnable(kOff[i]);
    glColorMask(mask[0], mask[1], mask[2], mask[3]);
    glBindSampler(0, static_cast<GLuint>(sampler));
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(tex));
    glActiveTexture(static_cast<GLenum>(active));
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    glBindVertexArray(static_cast<GLuint>(vao));
    glUseProgram(static_cast<GLuint>(prog));
}

struct {
    VkDescriptorSetLayout set = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE;
    VkPipeline pipe = VK_NULL_HANDLE;
    vk::GpuImage copy{};
} g_vk;

void vk_shutdown() {
    vk::destroy_image_now(g_vk.copy);
    vkDestroyPipeline(vk::device(), g_vk.pipe, nullptr);
    vkDestroyShaderModule(vk::device(), g_vk.vs, nullptr);
    vkDestroyShaderModule(vk::device(), g_vk.fs, nullptr);
    vkDestroyPipelineLayout(vk::device(), g_vk.layout, nullptr);
    vkDestroyDescriptorSetLayout(vk::device(), g_vk.set, nullptr);
    g_vk = {};
}

bool vk_ready() {
    if (g_vk.layout != VK_NULL_HANDLE) return g_vk.pipe != VK_NULL_HANDLE;
    static bool registered = false;
    if (!registered) {
        registered = true;
        vk::register_shutdown_callback(vk_shutdown);
    }
    const VkDescriptorSetLayoutBinding b{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo si{};
    si.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    si.bindingCount = 1;
    si.pBindings = &b;
    vkCreateDescriptorSetLayout(vk::device(), &si, nullptr, &g_vk.set);
    const VkPushConstantRange pc{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 2 * sizeof(float)};
    VkPipelineLayoutCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    li.setLayoutCount = 1;
    li.pSetLayouts = &g_vk.set;
    li.pushConstantRangeCount = 1;
    li.pPushConstantRanges = &pc;
    vkCreatePipelineLayout(vk::device(), &li, nullptr, &g_vk.layout);
    g_vk.vs = vk::create_shader_module(vk::shaders::kMrpAoVs, sizeof(vk::shaders::kMrpAoVs));
    g_vk.fs = vk::create_shader_module(vk::shaders::kMrpFxaaFs, sizeof(vk::shaders::kMrpFxaaFs));
    vk::GraphicsPipelineDesc d{};
    d.layout = g_vk.layout;
    d.vs = g_vk.vs;
    d.fs = g_vk.fs;
    d.depth_test = false;
    d.depth_write = false;
    d.color_write_mask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;  // (the alpha is the game's)
    g_vk.pipe = vk::create_graphics_pipeline(d);
    if (g_vk.pipe == VK_NULL_HANDLE) std::fprintf(stderr, "[fxaa] the pipeline failed: Anti-Aliasing off\n");
    return g_vk.pipe != VK_NULL_HANDLE;
}

void vk_pass(const rac1::gs::Viewport& v) {
    vk::ensure_rendering();  // (the target's formats, which the pipeline takes the first time)
    if (!vk_ready()) return;
    vk::GpuImage& src = vk::active_color_image();
    const uint32_t w = static_cast<uint32_t>(v.w), h = static_cast<uint32_t>(v.h);
    if (g_vk.copy.image == VK_NULL_HANDLE || g_vk.copy.width != w || g_vk.copy.height != h || g_vk.copy.format != src.format) {
        vk::destroy_image(g_vk.copy);
        if (!vk::create_image(w, h, src.format, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, g_vk.copy)) return;
    }
    int vp[4] = {}, sc[4] = {};
    vk::get_viewport(vp);
    const bool scissor = vk::get_scissor(sc);
    vk::copy_image(src, v.x, v.y, g_vk.copy, 0, 0, v.w, v.h, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    vk::set_scissor(false);
    vk::set_viewport(v.x, v.y, v.w, v.h);
    vk::ensure_rendering();
    const VkDescriptorSet ds = vk::alloc_descriptor_set(g_vk.set);
    const VkDescriptorImageInfo ii{vk::get_sampler(VK_FILTER_LINEAR, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE),
                                   g_vk.copy.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet wr{};
    wr.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    wr.dstSet = ds;
    wr.descriptorCount = 1;
    wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    wr.pImageInfo = &ii;
    vkUpdateDescriptorSets(vk::device(), 1, &wr, 0, nullptr);
    const float texel[2] = {1.0f / static_cast<float>(v.w), 1.0f / static_cast<float>(v.h)};
    const VkCommandBuffer cb = vk::cmd();
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_vk.pipe);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_vk.layout, 0, 1, &ds, 0, nullptr);
    vkCmdPushConstants(cb, g_vk.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof texel, texel);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vk::set_viewport(vp[0], vp[1], vp[2], vp[3]);
    if (scissor) vk::set_scissor(true, sc[0], sc[1], sc[2], sc[3]);
}
}  // namespace

// orig: (host) see mrp_fxaa.h
void mrp_fxaa_pass(const rac1::gs::Viewport& v) {
    if (v.w <= 0 || v.h <= 0) return;
    if (vk::is_active()) vk_pass(v);
    else gl_pass(v);
}

}  // namespace rac1
