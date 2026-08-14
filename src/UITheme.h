#pragma once
#include "imgui.h"

inline void ApplyTerminalMinimalistTheme() {
    ImGuiStyle& style = ImGui::GetStyle();
    
    // Minimalist crisp terminal spacing (sharp corners, zero rounding)
    style.WindowPadding     = ImVec2(10.0f, 10.0f);
    style.FramePadding      = ImVec2(8.0f, 5.0f);
    style.CellPadding       = ImVec2(8.0f, 5.0f);
    style.ItemSpacing       = ImVec2(8.0f, 6.0f);
    style.ItemInnerSpacing  = ImVec2(6.0f, 4.0f);
    style.TouchExtraPadding = ImVec2(0.0f, 0.0f);
    style.IndentSpacing     = 18.0f;
    style.ScrollbarSize     = 12.0f;
    style.GrabMinSize       = 10.0f;

    // Crisp 1px borders
    style.WindowBorderSize  = 1.0f;
    style.ChildBorderSize   = 1.0f;
    style.PopupBorderSize   = 1.0f;
    style.FrameBorderSize   = 1.0f;
    style.TabBorderSize     = 1.0f;

    // Authentic 0.0f rounding for sharp terminal aesthetic
    style.WindowRounding    = 0.0f;
    style.ChildRounding     = 0.0f;
    style.FrameRounding     = 0.0f;
    style.PopupRounding     = 0.0f;
    style.ScrollbarRounding = 0.0f;
    style.GrabRounding      = 0.0f;
    style.TabRounding       = 0.0f;

    ImVec4* colors = style.Colors;
    
    // Backgrounds - Pure Black & Deep Charcoal
    colors[ImGuiCol_Text]                  = ImVec4(0.88f, 0.92f, 0.88f, 1.00f); // Terminal off-white/pale green
    colors[ImGuiCol_TextDisabled]          = ImVec4(0.40f, 0.45f, 0.42f, 1.00f); // Muted comment text
    colors[ImGuiCol_WindowBg]              = ImVec4(0.00f, 0.00f, 0.00f, 1.00f); // Pure Black
    colors[ImGuiCol_ChildBg]               = ImVec4(0.03f, 0.04f, 0.03f, 1.00f); // Pitch dark background
    colors[ImGuiCol_PopupBg]               = ImVec4(0.05f, 0.06f, 0.05f, 0.98f); // Dark modal popup
    colors[ImGuiCol_Border]                = ImVec4(0.18f, 0.24f, 0.19f, 0.90f); // Subtle terminal matrix green border
    colors[ImGuiCol_BorderShadow]          = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
    
    // Inputs & Frames
    colors[ImGuiCol_FrameBg]               = ImVec4(0.06f, 0.08f, 0.06f, 1.00f);
    colors[ImGuiCol_FrameBgHovered]        = ImVec4(0.10f, 0.14f, 0.10f, 1.00f);
    colors[ImGuiCol_FrameBgActive]         = ImVec4(0.12f, 0.18f, 0.13f, 1.00f);
    
    // Title & Menu Bar
    colors[ImGuiCol_TitleBg]               = ImVec4(0.00f, 0.00f, 0.00f, 1.00f);
    colors[ImGuiCol_TitleBgActive]         = ImVec4(0.04f, 0.06f, 0.04f, 1.00f);
    colors[ImGuiCol_TitleBgCollapsed]      = ImVec4(0.00f, 0.00f, 0.00f, 1.00f);
    colors[ImGuiCol_MenuBarBg]             = ImVec4(0.03f, 0.04f, 0.03f, 1.00f);
    
    // Scrollbars
    colors[ImGuiCol_ScrollbarBg]           = ImVec4(0.02f, 0.03f, 0.02f, 0.80f);
    colors[ImGuiCol_ScrollbarGrab]         = ImVec4(0.18f, 0.28f, 0.20f, 0.85f);
    colors[ImGuiCol_ScrollbarGrabHovered]  = ImVec4(0.00f, 0.80f, 0.40f, 0.80f); // Phosphor green hover
    colors[ImGuiCol_ScrollbarGrabActive]   = ImVec4(0.00f, 0.95f, 0.48f, 1.00f); // Bright green active
    
    // Checkbox / Radio / Slider
    colors[ImGuiCol_CheckMark]             = ImVec4(0.00f, 0.95f, 0.45f, 1.00f); // Terminal green
    colors[ImGuiCol_SliderGrab]            = ImVec4(0.00f, 0.80f, 0.40f, 1.00f);
    colors[ImGuiCol_SliderGrabActive]      = ImVec4(0.00f, 1.00f, 0.50f, 1.00f);
    
    // Buttons
    colors[ImGuiCol_Button]                = ImVec4(0.08f, 0.11f, 0.09f, 1.00f);
    colors[ImGuiCol_ButtonHovered]         = ImVec4(0.12f, 0.20f, 0.14f, 1.00f);
    colors[ImGuiCol_ButtonActive]          = ImVec4(0.00f, 0.65f, 0.35f, 0.70f);
    
    // Headers & List Selections
    colors[ImGuiCol_Header]                = ImVec4(0.08f, 0.16f, 0.10f, 0.90f);
    colors[ImGuiCol_HeaderHovered]         = ImVec4(0.12f, 0.24f, 0.15f, 0.95f);
    colors[ImGuiCol_HeaderActive]          = ImVec4(0.15f, 0.32f, 0.19f, 1.00f);
    
    // Separators
    colors[ImGuiCol_Separator]             = ImVec4(0.16f, 0.22f, 0.17f, 0.90f);
    colors[ImGuiCol_SeparatorHovered]      = ImVec4(0.00f, 0.80f, 0.40f, 0.80f);
    colors[ImGuiCol_SeparatorActive]       = ImVec4(0.00f, 0.95f, 0.48f, 1.00f);
    
    // Resize Grips
    colors[ImGuiCol_ResizeGrip]            = ImVec4(0.12f, 0.18f, 0.13f, 0.40f);
    colors[ImGuiCol_ResizeGripHovered]     = ImVec4(0.00f, 0.80f, 0.40f, 0.70f);
    colors[ImGuiCol_ResizeGripActive]      = ImVec4(0.00f, 0.95f, 0.48f, 0.90f);
    
    // Tables (Minimalist Terminal Matrix Look)
    colors[ImGuiCol_TableHeaderBg]         = ImVec4(0.06f, 0.08f, 0.06f, 1.00f); // Dark header bar
    colors[ImGuiCol_TableBorderStrong]     = ImVec4(0.20f, 0.28f, 0.22f, 1.00f); // Crisp grid outer borders
    colors[ImGuiCol_TableBorderLight]      = ImVec4(0.12f, 0.16f, 0.13f, 0.85f); // Subtle grid lines
    colors[ImGuiCol_TableRowBg]            = ImVec4(0.00f, 0.00f, 0.00f, 1.00f); // Pure Black row
    colors[ImGuiCol_TableRowBgAlt]         = ImVec4(0.03f, 0.04f, 0.03f, 1.00f); // Alternate deep dark row

    colors[ImGuiCol_NavHighlight]          = ImVec4(0.00f, 0.95f, 0.45f, 1.00f);
}
