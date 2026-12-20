// What the PC's debug tools (src/_devtools) and multiplayer pages call of a desktop that the Wii U has not: Dear ImGui's GLFW,
// OpenGL and Vulkan backends (the Wii U's debug menu is its own, debug_menu.cpp), GLFW's clock, text input and clipboard, and a
// child process. None of them runs there; they are here so that the PC's sources link unchanged.
#include <imgui.h>
#include <backends/imgui_impl_glfw.h>
#include <backends/imgui_impl_opengl3.h>
#include <backends/imgui_impl_vulkan.h>

#include <GLFW/glfw3.h>
#include <coreinit/time.h>

#include <sys/types.h>

bool ImGui_ImplGlfw_InitForOpenGL(GLFWwindow*, bool) { return false; }
bool ImGui_ImplGlfw_InitForVulkan(GLFWwindow*, bool) { return false; }
void ImGui_ImplGlfw_Shutdown() {}
void ImGui_ImplGlfw_NewFrame() {}
bool ImGui_ImplOpenGL3_Init(const char*) { return false; }
void ImGui_ImplOpenGL3_Shutdown() {}
void ImGui_ImplOpenGL3_NewFrame() {}
void ImGui_ImplOpenGL3_RenderDrawData(ImDrawData*) {}
bool ImGui_ImplVulkan_Init(ImGui_ImplVulkan_InitInfo*) { return false; }
void ImGui_ImplVulkan_Shutdown() {}
void ImGui_ImplVulkan_NewFrame() {}
void ImGui_ImplVulkan_RenderDrawData(ImDrawData*, VkCommandBuffer, VkPipeline) {}
bool ImGui_ImplVulkan_CreateFontsTexture() { return false; }
VkDescriptorSet ImGui_ImplVulkan_AddTexture(VkSampler, VkImageView, VkImageLayout) { return VK_NULL_HANDLE; }
void ImGui_ImplVulkan_RemoveTexture(VkDescriptorSet) {}
bool ImGui_ImplVulkan_LoadFunctions(PFN_vkVoidFunction (*)(const char*, void*), void*) { return false; }

// (GLFW: the time since the start, in seconds, from the console's clock)
double glfwGetTime() {
    static const OSTime start = OSGetTime();
    return static_cast<double>(OSTicksToMicroseconds(OSGetTime() - start)) / 1e6;
}
GLFWkeyfun glfwSetKeyCallback(GLFWwindow*, GLFWkeyfun) { return nullptr; }
GLFWcharfun glfwSetCharCallback(GLFWwindow*, GLFWcharfun) { return nullptr; }
void glfwSetClipboardString(GLFWwindow*, const char*) {}
const char* glfwGetClipboardString(GLFWwindow*) { return nullptr; }

extern "C" {
pid_t waitpid(pid_t, int*, int) { return -1; }
int execvp(const char*, char* const[]) { return -1; }
}
