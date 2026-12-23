// The settings menu (Ctrl+O): Dear ImGui over the finished picture, made from the table OPTS. The game's thread feeds it
// the window's messages, the renderer's draws it: one lock around both.
#include "gfx.h"
#include "rt.h"
#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include <algorithm>
#include <mutex>

bool g_menu;
static std::mutex s_mx;
static bool s_ready;
static float s_ui = 1;
static POINT s_mouse;

static ImGuiKey key_of(WPARAM w)
{
	switch (w) {
	case VK_TAB: return ImGuiKey_Tab; case VK_LEFT: return ImGuiKey_LeftArrow; case VK_RIGHT: return ImGuiKey_RightArrow;
	case VK_UP: return ImGuiKey_UpArrow; case VK_DOWN: return ImGuiKey_DownArrow; case VK_RETURN: return ImGuiKey_Enter;
	case VK_BACK: return ImGuiKey_Backspace; case VK_DELETE: return ImGuiKey_Delete; case VK_HOME: return ImGuiKey_Home;
	case VK_END: return ImGuiKey_End; case VK_SPACE: return ImGuiKey_Space;
	}
	return ImGuiKey_None;
}

bool menu_message(UINT m, WPARAM w, LPARAM l) // (the game's thread) true: it was ours
{
	if (!g_menu) return false;
	std::lock_guard<std::mutex> k(s_mx);
	if (!s_ready) return m >= WM_KEYFIRST && m <= WM_MOUSELAST;
	ImGuiIO& io = ImGui::GetIO();
	switch (m) {
	case WM_MOUSEMOVE: s_mouse = { (short)LOWORD(l), (short)HIWORD(l) }; return true;
	case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: s_mouse = { (short)LOWORD(l), (short)HIWORD(l) }; io.AddMousePosEvent((float)s_mouse.x, (float)s_mouse.y); io.AddMouseButtonEvent(0, true); return true;
	case WM_LBUTTONUP: io.AddMouseButtonEvent(0, false); return true;
	case WM_MOUSEWHEEL: io.AddMouseWheelEvent(0, (short)HIWORD(w) / 120.f); return true;
	case WM_KEYDOWN: case WM_KEYUP:
		if (m == WM_KEYDOWN && w == VK_ESCAPE) { menu_open(false); return true; }
		if (w == VK_CONTROL) io.AddKeyEvent(ImGuiMod_Ctrl, m == WM_KEYDOWN);
		if (ImGuiKey i = key_of(w)) io.AddKeyEvent(i, m == WM_KEYDOWN);
		return true;
	case WM_CHAR: io.AddInputCharacter((unsigned)w); return true;
	}
	return m >= WM_KEYFIRST && m <= WM_MOUSELAST;
}

void menu_open(bool on)
{
	if (g_menu && !on) config_save();
	g_menu = on;
}

static void init(int h)
{
	ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO();
	io.IniFilename = nullptr;
	io.BackendFlags |= ImGuiBackendFlags_HasMouseCursors;
	s_ui = std::clamp(h / 1080.f, 1.f, 4.f);
	char font[MAX_PATH];
	GetWindowsDirectoryA(font, MAX_PATH);
	strcat_s(font, "\\Fonts\\segoeui.ttf");
	if (GetFileAttributesA(font) == INVALID_FILE_ATTRIBUTES || !io.Fonts->AddFontFromFileTTF(font, 18 * s_ui)) {
		ImFontConfig fc;
		fc.SizePixels = 13 * s_ui;
		io.Fonts->AddFontDefault(&fc);
	}
	ImGui::StyleColorsDark();
	ImGuiStyle& st = ImGui::GetStyle();
	st.WindowRounding = st.FrameRounding = st.GrabRounding = st.TabRounding = 4;
	st.Colors[ImGuiCol_WindowBg].w = .94f;
	st.ScaleAllSizes(s_ui);
	ImGui_ImplOpenGL3_Init("#version 460 core");
}

void menu_frame(int w, int h, float fps) // (the renderer's thread) into the bound framebuffer
{
	if (!g_menu) return;
	std::lock_guard<std::mutex> k(s_mx);
	if (!s_ready) init(h), s_ready = true;
	ImGuiIO& io = ImGui::GetIO();
	io.DisplaySize = ImVec2((float)w, (float)h);
	static LARGE_INTEGER last;
	LARGE_INTEGER q, hz;
	QueryPerformanceCounter(&q), QueryPerformanceFrequency(&hz);
	io.DeltaTime = std::clamp(float(q.QuadPart - last.QuadPart) / hz.QuadPart, 1e-4f, .2f);
	last = q;
	if (!g_test && g_hwnd) GetCursorPos(&s_mouse), ScreenToClient(g_hwnd, &s_mouse); // (the game looks at its messages 16 times a second)
	io.AddMousePosEvent((float)s_mouse.x, (float)s_mouse.y);
	ImGui_ImplOpenGL3_NewFrame();
	ImGui::NewFrame();
	ImGui::SetNextWindowPos(ImVec2(w * .5f, h * .5f), ImGuiCond_Appearing, ImVec2(.5f, .5f));
	bool open = true;
	if (ImGui::Begin("Cossacks HD", &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::TextDisabled("%.0f fps   Ctrl+O or Esc closes   Ctrl+Shift+O: HD on/off", fps);
		ImGui::TextDisabled("%s", rt_status());
		ImGui::PushItemWidth(320 * s_ui);
		if (ImGui::BeginTabBar("tabs")) {
			bool tab = false;
			for (int i = 0; i < N_OPTS; i++) {
				const Opt& o = OPTS[i];
				if (!o.key) {
					if (tab) ImGui::EndTabItem();
					tab = ImGui::BeginTabItem(o.label);
					continue;
				}
				if (!tab) continue;
				if (o.items) ImGui::Combo(o.label, &(cfg.*o.i), o.items);
				else if (o.i && o.lo == 0 && o.hi == 1) {
					bool b = cfg.*o.i != 0;
					if (ImGui::Checkbox(o.label, &b)) cfg.*o.i = b;
				} else if (o.i) ImGui::SliderInt(o.label, &(cfg.*o.i), (int)o.lo, (int)o.hi, "%d", ImGuiSliderFlags_AlwaysClamp);
				else ImGui::SliderFloat(o.label, &(cfg.*o.f), o.lo, o.hi, o.hi >= 20 ? "%.0f" : "%.2f", ImGuiSliderFlags_AlwaysClamp);
				if (o.help && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", o.help);
			}
			if (tab) ImGui::EndTabItem();
			ImGui::EndTabBar();
		}
		ImGui::PopItemWidth();
		ImGui::Separator();
		if (ImGui::Button("Defaults")) {
			const Config d, c = cfg;
			cfg = d;
			cfg.fullscreen = c.fullscreen;
		}
		ImGui::SameLine();
		if (ImGui::Button("Close")) open = false;
		ImGui::SameLine();
		ImGui::TextDisabled("Saved when closed");
	}
	ImGui::End();
	if (!open) menu_open(false);
	ImGui::Render();
	ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}
