#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <vector>
#include <string>
#include "imgui.h"
#include "TableData.h"

enum class GraphMode {
    Surface3D,
    PointCloud3D,
    Wireframe3D,
    Scatter2D
};

enum class ColorPalette {
    TurboRGB,
    JetRGB,
    Plasma,
    MatrixNeon,
    FireAmber
};

class GraphRenderer {
public:
    GraphRenderer();

    void Render(ImVec2 canvasPos, ImVec2 canvasSize,
                const std::vector<DataPoint3D>& points,
                const std::string& labelX, const std::string& labelY, const std::string& labelZ,
                float minX, float maxX, float minY, float maxY, float minZ, float maxZ,
                float deltaTime);

    void Render2DHighRes(ImDrawList* drawList, ImVec2 canvasPos, ImVec2 canvasSize,
                         const std::vector<DataPoint2D>& points,
                         const std::string& labelX, const std::string& labelY,
                         float minX, float maxX, float minY, float maxY,
                         float deltaTime);

    void Reset2DView() {
        zoomLevelX = 1.0f;
        panOffsetX = 0.0f;
    }

    // 3D Controls
    GraphMode mode = GraphMode::Surface3D;
    ColorPalette palette = ColorPalette::TurboRGB;
    bool autoSpin = true;
    float spinSpeed = 0.5f;
    bool showGrid = true;
    bool showAxes = true;
    bool showDropLines = true;
    bool showLabels = true;
    bool showPointsOnSurface = false;
    bool showScaleNumbers = true;
    int gridStepCount = 5;   // Grid scale steps
    int gridResolution = 24; // Surface mesh resolution (24x24)

    // 3D Camera angles
    float yaw = 45.0f;
    float pitch = 28.0f;
    float distance = 3.2f;

    // 2D High-Res Zoom, Pan & Dynamic LOD Controls
    float zoomLevelX = 1.0f;       // 1.0 = 100% (Full dataset), 10.0 = 10x, 1000.0 = 1000x
    float panOffsetX = 0.0f;       // 0.0 to 1.0 (Horizontal scroll offset)
    bool showCrosshair = true;
    bool showAreaFill = true;
    bool showMinimap = true;
    int plotType2D = 0;            // 0: Neon Glow Line & Area, 1: Solid Line, 2: Min-Max Ribbon / Candle, 3: Scatter Dots
    
    // Dynamic LOD telemetry stats
    float activeLodRatio = 1.0f;
    size_t activeVisiblePoints = 0;
    std::string activeLodStageText = "1:1 RAW HIGH-RES";

private:
    ImU32 GetColorFromValue(float normalizedZ, float alpha = 1.0f);
    void Render3D(ImDrawList* drawList, ImVec2 canvasPos, ImVec2 canvasSize,
                  const std::vector<DataPoint3D>& points,
                  const std::string& labelX, const std::string& labelY, const std::string& labelZ,
                  float minX, float maxX, float minY, float maxY, float minZ, float maxZ);
    void Render2D(ImDrawList* drawList, ImVec2 canvasPos, ImVec2 canvasSize,
                  const std::vector<DataPoint3D>& points,
                  const std::string& labelX, const std::string& labelY,
                  float minX, float maxX, float minY, float maxY);

    bool m_isDragging = false;
    ImVec2 m_lastMousePos{ 0, 0 };

    bool m_isDragging2D = false;
    ImVec2 m_lastMousePos2D{ 0, 0 };
    bool m_isDraggingMinimap = false;

    // Surface Mesh Cache (Zero per-frame splatting recalculation)
    std::vector<float> m_cachedNormZGrid;
    size_t m_cachedPointsCount = 0;
    int m_cachedGridRes = 0;
    float m_cachedMinX = 0, m_cachedMaxX = 0;
    float m_cachedMinY = 0, m_cachedMaxY = 0;
    float m_cachedMinZ = 0, m_cachedMaxZ = 0;
};
