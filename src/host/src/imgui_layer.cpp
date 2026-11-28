#include "imgui_layer.h"

#include <d3d11.h>

#include <vector>

#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx11.h>

namespace qpk::host {
namespace {

// Subset the atlas to Latin, common punctuation and the fixed Chinese strings
// the Host chrome actually renders. Document text glyphs that are not in this
// subset fall back to boxes rather than pulling the full CJK range into the
// atlas, which would blow the 4096x4096 texture budget.
std::vector<ImWchar> BuildUiGlyphRanges() {
  ImFontGlyphRangesBuilder builder;
  builder.AddRanges(ImGui::GetIO().Fonts->GetGlyphRangesDefault());
  const ImWchar cjk_punct[] = {0x3000, 0x303F, 0};
  const ImWchar fullwidth[] = {0xFF00, 0xFFEF, 0};
  builder.AddRanges(cjk_punct);
  builder.AddRanges(fullwidth);

  const char* kUiStrings[] = {
      "正在加载",       "重试",       "用默认应用打开", "复制路径",
      "在文件夹中显示", "关闭",       "行",           "暂不支持预览该格式",
      "可用默认应用打开", "第",        "个",           "缩放",
      "详情",          "打开",       "取消",
  };
  for (const char* text : kUiStrings) builder.AddText(text);

  ImVector<ImWchar> built;
  builder.BuildRanges(&built);
  return std::vector<ImWchar>(built.Data, built.Data + built.Size);
}

}  // namespace

ImGuiLayer::~ImGuiLayer() { Shutdown(); }

bool ImGuiLayer::Init(HWND hwnd, ID3D11Device* device, ID3D11DeviceContext* context) {
  hwnd_ = hwnd;
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;  // never write imgui.ini next to the executable

  if (!ImGui_ImplWin32_Init(hwnd_)) return false;
  if (!ImGui_ImplDX11_Init(device, context)) return false;

  LoadFonts(dpi_ / 96.0f);
  initialized_ = true;
  return true;
}

void ImGuiLayer::Shutdown() {
  if (!initialized_) return;
  ImGui_ImplDX11_Shutdown();
  ImGui_ImplWin32_Shutdown();
  ImGui::DestroyContext();
  initialized_ = false;
}

void ImGuiLayer::LoadFonts(float scale) {
  ImGuiIO& io = ImGui::GetIO();
  io.Fonts->Clear();
  io.Fonts->TexWidth = 4096;
  io.Fonts->TexHeight = 4096;

  const float size = 15.0f * scale;
  static const std::vector<ImWchar> ranges = BuildUiGlyphRanges();
  ImFont* font = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\msyh.ttc", size, nullptr,
                                              ranges.data());
  if (font == nullptr) {
    // System font missing: keep ImGui's default font instead of crashing;
    // Chinese glyphs render as boxes in that case.
    io.Fonts->AddFontDefault();
  }
  io.Fonts->Build();
}

void ImGuiLayer::NewFrame() {
  ImGui_ImplWin32_NewFrame();
  ImGui_ImplDX11_NewFrame();
  ImGui::NewFrame();
}

void ImGuiLayer::Render() {
  ImGui::Render();
  ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
}

void ImGuiLayer::ApplyDpi(UINT dpi) {
  dpi_ = dpi;
  if (!initialized_) return;
  LoadFonts(dpi_ / 96.0f);
  InvalidateDeviceObjects();
  RecreateDeviceObjects();
}

void ImGuiLayer::InvalidateDeviceObjects() {
  if (initialized_) ImGui_ImplDX11_InvalidateDeviceObjects();
}

void ImGuiLayer::RecreateDeviceObjects() {
  if (initialized_) ImGui_ImplDX11_CreateDeviceObjects();
}

}  // namespace qpk::host
