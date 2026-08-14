#ifndef NOMINMAX
#define NOMINMAX
#endif
#define _USE_MATH_DEFINES
#include "GraphRenderer.h"
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif
#include <cmath>
#include <algorithm>
#include <sstream>
#include <iomanip>

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    Vec3() = default;
    Vec3(float _x, float _y, float _z) : x(_x), y(_y), z(_z) {}
};

struct Vec4 {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;
    Vec4() = default;
    Vec4(float _x, float _y, float _z, float _w = 1.0f) : x(_x), y(_y), z(_z), w(_w) {}
};

struct Mat4 {
    float m[4][4]{};
    static Mat4 Identity() {
        Mat4 r;
        for (int i = 0; i < 4; ++i) r.m[i][i] = 1.0f;
        return r;
    }
    static Mat4 RotateX(float rad) {
        Mat4 r = Identity();
        float c = std::cos(rad), s = std::sin(rad);
        r.m[1][1] = c;  r.m[1][2] = -s;
        r.m[2][1] = s;  r.m[2][2] = c;
        return r;
    }
    static Mat4 RotateY(float rad) {
        Mat4 r = Identity();
        float c = std::cos(rad), s = std::sin(rad);
        r.m[0][0] = c;  r.m[0][2] = s;
        r.m[2][0] = -s; r.m[2][2] = c;
        return r;
    }
    static Mat4 RotateZ(float rad) {
        Mat4 r = Identity();
        float c = std::cos(rad), s = std::sin(rad);
        r.m[0][0] = c;  r.m[0][1] = -s;
        r.m[1][0] = s;  r.m[1][1] = c;
        return r;
    }
    Vec4 Transform(const Vec4& v) const {
        return Vec4(
            m[0][0]*v.x + m[0][1]*v.y + m[0][2]*v.z + m[0][3]*v.w,
            m[1][0]*v.x + m[1][1]*v.y + m[1][2]*v.z + m[1][3]*v.w,
            m[2][0]*v.x + m[2][1]*v.y + m[2][2]*v.z + m[2][3]*v.w,
            m[3][0]*v.x + m[3][1]*v.y + m[3][2]*v.z + m[3][3]*v.w
        );
    }
};

static inline float Clamp01(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

static std::string FormatTickNumber(float val) {
    char buf[64];
    float absVal = std::abs(val);
    if (absVal >= 1000000.0f) {
        std::snprintf(buf, sizeof(buf), "%.1fM", val / 1000000.0f);
    } else if (absVal >= 1000.0f) {
        std::snprintf(buf, sizeof(buf), "%.1fK", val / 1000.0f);
    } else if (absVal == 0.0f || absVal >= 10.0f) {
        if (std::abs(val - std::round(val)) < 0.001f) {
            std::snprintf(buf, sizeof(buf), "%.0f", val);
        } else {
            std::snprintf(buf, sizeof(buf), "%.1f", val);
        }
    } else if (absVal >= 1.0f) {
        std::snprintf(buf, sizeof(buf), "%.2f", val);
    } else {
        std::snprintf(buf, sizeof(buf), "%.3f", val);
    }
    return std::string(buf);
}

GraphRenderer::GraphRenderer() = default;

ImU32 GraphRenderer::GetColorFromValue(float t, float alpha) {
    t = Clamp01(t);
    float r = 0.0f, g = 0.0f, b = 0.0f;

    switch (palette) {
    case ColorPalette::TurboRGB: {
        // Rainbow / Turbo gradient (Blue -> Cyan -> Green -> Yellow -> Red)
        if (t < 0.25f) {
            float k = t / 0.25f;
            r = 0.1f * (1.0f - k);
            g = 0.2f + 0.7f * k;
            b = 0.9f;
        } else if (t < 0.50f) {
            float k = (t - 0.25f) / 0.25f;
            r = 0.0f;
            g = 0.9f + 0.1f * k;
            b = 0.9f * (1.0f - k);
        } else if (t < 0.75f) {
            float k = (t - 0.50f) / 0.25f;
            r = 0.9f * k;
            g = 1.0f - 0.1f * k;
            b = 0.0f;
        } else {
            float k = (t - 0.75f) / 0.25f;
            r = 0.9f + 0.1f * k;
            g = 0.9f * (1.0f - k);
            b = 0.2f * k;
        }
        break;
    }
    case ColorPalette::JetRGB: {
        // Classic Jet spectrum
        r = Clamp01(1.5f - std::abs(4.0f * t - 3.0f));
        g = Clamp01(1.5f - std::abs(4.0f * t - 2.0f));
        b = Clamp01(1.5f - std::abs(4.0f * t - 1.0f));
        break;
    }
    case ColorPalette::Plasma: {
        // Purple -> Pink -> Yellow
        r = Clamp01(0.2f + 0.8f * t);
        g = Clamp01(0.1f + 0.8f * std::sin(t * 3.14159f));
        b = Clamp01(0.9f * (1.0f - t));
        break;
    }
    case ColorPalette::MatrixNeon: {
        // Deep emerald -> Bright lime green
        r = 0.05f + 0.3f * t;
        g = 0.35f + 0.65f * t;
        b = 0.10f + 0.4f * (1.0f - t);
        break;
    }
    case ColorPalette::FireAmber: {
        // Black -> Deep Amber -> Bright White-Gold
        r = Clamp01(1.2f * t);
        g = Clamp01(0.9f * (t * t));
        b = Clamp01(0.4f * (t * t * t));
        break;
    }
    }

    return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, alpha));
}

void GraphRenderer::Render(ImVec2 canvasPos, ImVec2 canvasSize,
                           const std::vector<DataPoint3D>& points,
                           const std::string& labelX, const std::string& labelY, const std::string& labelZ,
                           float minX, float maxX, float minY, float maxY, float minZ, float maxZ,
                           float deltaTime)
{
    ImDrawList* drawList = ImGui::GetWindowDrawList();

    // Background Canvas
    drawList->AddRectFilled(canvasPos, ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y), ImGui::GetColorU32(ImVec4(0.00f, 0.01f, 0.00f, 1.0f)));
    drawList->AddRect(canvasPos, ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y), ImGui::GetColorU32(ImVec4(0.15f, 0.22f, 0.16f, 1.0f)));

    // Handle mouse drag rotation
    ImGuiIO& io = ImGui::GetIO();
    bool isHovered = ImGui::IsMouseHoveringRect(canvasPos, ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y));

    if (isHovered) {
        if (ImGui::IsMouseClicked(0)) {
            m_isDragging = true;
            m_lastMousePos = io.MousePos;
        }
        // Zoom with mouse wheel
        if (io.MouseWheel != 0.0f) {
            distance -= io.MouseWheel * 0.25f;
            if (distance < 1.5f) distance = 1.5f;
            if (distance > 8.0f) distance = 8.0f;
        }
    }

    if (m_isDragging) {
        if (ImGui::IsMouseDown(0)) {
            float dx = io.MousePos.x - m_lastMousePos.x;
            float dy = io.MousePos.y - m_lastMousePos.y;
            yaw += dx * 0.45f;
            pitch += dy * 0.45f;
            if (pitch > 85.0f) pitch = 85.0f;
            if (pitch < -85.0f) pitch = -85.0f;
            m_lastMousePos = io.MousePos;
        } else {
            m_isDragging = false;
        }
    }

    // Auto-spin logic
    if (autoSpin && !m_isDragging) {
        yaw += spinSpeed * 45.0f * deltaTime;
        if (yaw > 360.0f) yaw -= 360.0f;
    }

    if (mode == GraphMode::Scatter2D) {
        Render2D(drawList, canvasPos, canvasSize, points, labelX, labelY, minX, maxX, minY, maxY);
    } else {
        Render3D(drawList, canvasPos, canvasSize, points, labelX, labelY, labelZ, minX, maxX, minY, maxY, minZ, maxZ);
    }
}

void GraphRenderer::Render3D(ImDrawList* drawList, ImVec2 canvasPos, ImVec2 canvasSize,
                            const std::vector<DataPoint3D>& points,
                            const std::string& labelX, const std::string& labelY, const std::string& labelZ,
                            float minX, float maxX, float minY, float maxY, float minZ, float maxZ)
{
    float radYaw = yaw * (float)M_PI / 180.0f;
    float radPitch = pitch * (float)M_PI / 180.0f;

    // View Transformation Matrices
    Mat4 rotY = Mat4::RotateY(radYaw);
    Mat4 rotX = Mat4::RotateX(radPitch);
    
    // Combined rotation
    Mat4 worldMatrix = Mat4::Identity();
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            worldMatrix.m[r][c] = rotX.m[r][0]*rotY.m[0][c] + rotX.m[r][1]*rotY.m[1][c] + rotX.m[r][2]*rotY.m[2][c] + rotX.m[r][3]*rotY.m[3][c];
        }
    }

    ImVec2 center(canvasPos.x + canvasSize.x * 0.5f, canvasPos.y + canvasSize.y * 0.52f);
    float fovScale = std::min(canvasSize.x, canvasSize.y) * 0.75f;

    // 3D Point to 2D Screen projection helper
    auto Project = [&](const Vec3& pt, Vec3& outRotated, bool& visible) -> ImVec2 {
        Vec4 v(pt.x, pt.y, pt.z, 1.0f);
        Vec4 tr = worldMatrix.Transform(v);
        outRotated = Vec3(tr.x, tr.y, tr.z);

        float zCam = tr.z + distance;
        if (zCam <= 0.1f) {
            visible = false;
            return ImVec2(0, 0);
        }
        visible = true;
        float factor = fovScale / zCam;
        return ImVec2(center.x + tr.x * factor, center.y - tr.y * factor);
    };

    // -------------------------------------------------------------------------
    // 1. Draw 3D Bounding Box & Grid Lines
    // -------------------------------------------------------------------------
    if (showGrid) {
        ImU32 gridColor = ImGui::GetColorU32(ImVec4(0.12f, 0.20f, 0.14f, 0.6f));
        ImU32 boxColor = ImGui::GetColorU32(ImVec4(0.20f, 0.32f, 0.22f, 0.9f));

        // Floor Grid Lines (-1.0 to +1.0) and Step Scale Numbers
        int steps = std::max(2, std::min(gridStepCount, 12));
        ImU32 tickLineColor = ImGui::GetColorU32(ImVec4(0.35f, 0.55f, 0.38f, 0.9f));
        ImU32 tickTextColor = ImGui::GetColorU32(ImVec4(0.78f, 0.95f, 0.82f, 0.95f));

        for (int i = 0; i <= steps; ++i) {
            float t = -1.0f + (2.0f * i) / steps;
            
            // X-parallel lines along floor (Y = -1.0)
            Vec3 p1(t, -1.0f, -1.0f), p2(t, -1.0f, 1.0f);
            Vec3 r1, r2; bool v1, v2;
            ImVec2 s1 = Project(p1, r1, v1);
            ImVec2 s2 = Project(p2, r2, v2);
            if (v1 && v2) drawList->AddLine(s1, s2, gridColor, 1.0f);

            // Z-parallel lines along floor (Y = -1.0)
            Vec3 p3(-1.0f, -1.0f, t), p4(1.0f, -1.0f, t);
            ImVec2 s3 = Project(p3, r1, v1);
            ImVec2 s4 = Project(p4, r2, v2);
            if (v1 && v2) drawList->AddLine(s3, s4, gridColor, 1.0f);

            // Draw Scale Numbers & Tick Marks per Step
            if (showScaleNumbers) {
                float fraction = (float)i / steps;

                // 1. X-Axis scale numbers along front floor edge (t, -1.0, -1.0)
                float valX = minX + fraction * (maxX - minX);
                std::string strX = FormatTickNumber(valX);
                Vec3 pTickX(t, -1.0f, -1.0f);
                Vec3 pTickXEnd(t, -1.0f, -1.08f);
                Vec3 rTx, rTxEnd; bool vTx, vTxEnd;
                ImVec2 sTx = Project(pTickX, rTx, vTx);
                ImVec2 sTxEnd = Project(pTickXEnd, rTxEnd, vTxEnd);
                if (vTx && vTxEnd) {
                    drawList->AddLine(sTx, sTxEnd, tickLineColor, 1.5f);
                    drawList->AddText(ImVec2(sTxEnd.x - 12.0f, sTxEnd.y + 2.0f), tickTextColor, strX.c_str());
                }

                // 2. Y-Metric (Z-Depth) scale numbers along left floor edge (-1.0, -1.0, t)
                float valY = minY + fraction * (maxY - minY);
                std::string strY = FormatTickNumber(valY);
                Vec3 pTickY(-1.0f, -1.0f, t);
                Vec3 pTickYEnd(-1.08f, -1.0f, t);
                Vec3 rTy, rTyEnd; bool vTy, vTyEnd;
                ImVec2 sTy = Project(pTickY, rTy, vTy);
                ImVec2 sTyEnd = Project(pTickYEnd, rTyEnd, vTyEnd);
                if (vTy && vTyEnd) {
                    drawList->AddLine(sTy, sTyEnd, tickLineColor, 1.5f);
                    drawList->AddText(ImVec2(sTyEnd.x - 38.0f, sTyEnd.y - 6.0f), tickTextColor, strY.c_str());
                }

                // 3. Z-Metric (Altitude / Y in 3D) scale numbers along vertical corner (-1.0, t, -1.0)
                float valZ = minZ + fraction * (maxZ - minZ);
                std::string strZ = FormatTickNumber(valZ);
                Vec3 pTickZ(-1.0f, t, -1.0f);
                Vec3 pTickZEnd(-1.08f, t, -1.08f);
                Vec3 rTz, rTzEnd; bool vTz, vTzEnd;
                ImVec2 sTz = Project(pTickZ, rTz, vTz);
                ImVec2 sTzEnd = Project(pTickZEnd, rTzEnd, vTzEnd);
                if (vTz && vTzEnd) {
                    drawList->AddLine(sTz, sTzEnd, tickLineColor, 1.5f);
                    drawList->AddText(ImVec2(sTzEnd.x - 38.0f, sTzEnd.y - 6.0f), tickTextColor, strZ.c_str());
                }
            }
        }

        // Bounding Box 12 Edges
        Vec3 corners[8] = {
            Vec3(-1,-1,-1), Vec3(1,-1,-1), Vec3(1,1,-1), Vec3(-1,1,-1),
            Vec3(-1,-1, 1), Vec3(1,-1, 1), Vec3(1,1, 1), Vec3(-1,1, 1)
        };
        int edges[12][2] = {
            {0,1}, {1,2}, {2,3}, {3,0},
            {4,5}, {5,6}, {6,7}, {7,4},
            {0,4}, {1,5}, {2,6}, {3,7}
        };
        for (auto& edge : edges) {
            Vec3 r1, r2; bool v1, v2;
            ImVec2 s1 = Project(corners[edge[0]], r1, v1);
            ImVec2 s2 = Project(corners[edge[1]], r2, v2);
            if (v1 && v2) drawList->AddLine(s1, s2, boxColor, 1.0f);
        }
    }

    // -------------------------------------------------------------------------
    // 2. Generate and Render 3D RGB Surface Mesh (Cached Gaussian Splatting)
    // -------------------------------------------------------------------------
    if (mode == GraphMode::Surface3D || mode == GraphMode::Wireframe3D) {
        int N = gridResolution;
        bool needsRecalc = (m_cachedGridRes != N) ||
                           (m_cachedPointsCount != points.size()) ||
                           (m_cachedMinX != minX || m_cachedMaxX != maxX) ||
                           (m_cachedMinY != minY || m_cachedMaxY != maxY) ||
                           (m_cachedMinZ != minZ || m_cachedMaxZ != maxZ) ||
                           (m_cachedNormZGrid.size() != (size_t)(N * N));

        if (needsRecalc) {
            m_cachedGridRes = N;
            m_cachedPointsCount = points.size();
            m_cachedMinX = minX; m_cachedMaxX = maxX;
            m_cachedMinY = minY; m_cachedMaxY = maxY;
            m_cachedMinZ = minZ; m_cachedMaxZ = maxZ;

            std::vector<float> heightGrid(N * N, -1.0f);
            std::vector<float> weightGrid(N * N, 0.0f);
            m_cachedNormZGrid.assign(N * N, 0.0f);

            // Precalculated 5x5 Gaussian Kernel Lookup Table (zero std::exp overhead)
            static const float kGaussianKernel[5][5] = {
                { 0.00166f, 0.01832f, 0.04076f, 0.01832f, 0.00166f },
                { 0.01832f, 0.20190f, 0.44933f, 0.20190f, 0.01832f },
                { 0.04076f, 0.44933f, 1.00000f, 0.44933f, 0.04076f },
                { 0.01832f, 0.20190f, 0.44933f, 0.20190f, 0.01832f },
                { 0.00166f, 0.01832f, 0.04076f, 0.01832f, 0.00166f }
            };

            float spanX = std::max(0.0001f, maxX - minX);
            float spanY = std::max(0.0001f, maxY - minY);
            float spanZ = std::max(0.0001f, maxZ - minZ);

            // Populate height grid with fast Gaussian splatting
            for (const auto& pt : points) {
                float nx = (pt.x - minX) / spanX; // 0..1
                float ny = (pt.y - minY) / spanY; // 0..1
                float nz = (pt.z - minZ) / spanZ; // 0..1

                int gx = std::clamp((int)(nx * (N - 1)), 0, N - 1);
                int gy = std::clamp((int)(ny * (N - 1)), 0, N - 1);

                for (int dx = -2; dx <= 2; ++dx) {
                    int ix = gx + dx;
                    if (ix < 0 || ix >= N) continue;
                    for (int dy = -2; dy <= 2; ++dy) {
                        int iy = gy + dy;
                        if (iy >= 0 && iy < N) {
                            float w = kGaussianKernel[dx + 2][dy + 2];
                            size_t idx = ix * N + iy;
                            heightGrid[idx] += nz * w;
                            weightGrid[idx] += w;
                        }
                    }
                }
            }

            // Finalize height normalization
            for (int i = 0; i < N; ++i) {
                for (int j = 0; j < N; ++j) {
                    size_t idx = i * N + j;
                    if (weightGrid[idx] > 0.001f) {
                        m_cachedNormZGrid[idx] = Clamp01(heightGrid[idx] / weightGrid[idx]);
                    } else {
                        float u = (float)i / (N - 1);
                        float v = (float)j / (N - 1);
                        m_cachedNormZGrid[idx] = 0.25f + 0.25f * (std::sin(u * 6.28f) * std::cos(v * 6.28f) + 1.0f) * 0.5f;
                    }
                }
            }
        }

        // Surface polygons structure for depth sorting
        struct Quad3D {
            Vec3 v[4];
            ImVec2 s[4];
            float avgZ;
            ImU32 color;
            bool visible;
        };
        std::vector<Quad3D> quads;
        quads.reserve((N - 1) * (N - 1));

        for (int i = 0; i < N - 1; ++i) {
            for (int j = 0; j < N - 1; ++j) {
                float u0 = -1.0f + (2.0f * i) / (N - 1);
                float u1 = -1.0f + (2.0f * (i + 1)) / (N - 1);
                float v0 = -1.0f + (2.0f * j) / (N - 1);
                float v1 = -1.0f + (2.0f * (j + 1)) / (N - 1);

                // Heights (-1.0 to +1.0)
                float h00 = -1.0f + 2.0f * m_cachedNormZGrid[i * N + j];
                float h10 = -1.0f + 2.0f * m_cachedNormZGrid[(i + 1) * N + j];
                float h11 = -1.0f + 2.0f * m_cachedNormZGrid[(i + 1) * N + (j + 1)];
                float h01 = -1.0f + 2.0f * m_cachedNormZGrid[i * N + (j + 1)];

                Quad3D q;
                q.v[0] = Vec3(u0, h00, v0);
                q.v[1] = Vec3(u1, h10, v0);
                q.v[2] = Vec3(u1, h11, v1);
                q.v[3] = Vec3(u0, h01, v1);

                Vec3 r0, r1, r2, r3;
                bool vis0, vis1, vis2, vis3;
                q.s[0] = Project(q.v[0], r0, vis0);
                q.s[1] = Project(q.v[1], r1, vis1);
                q.s[2] = Project(q.v[2], r2, vis2);
                q.s[3] = Project(q.v[3], r3, vis3);

                q.visible = (vis0 && vis1 && vis2 && vis3);
                q.avgZ = (r0.z + r1.z + r2.z + r3.z) * 0.25f;

                float avgHeightNorm = (m_cachedNormZGrid[i * N + j] + 
                                       m_cachedNormZGrid[(i + 1) * N + j] + 
                                       m_cachedNormZGrid[(i + 1) * N + (j + 1)] + 
                                       m_cachedNormZGrid[i * N + (j + 1)]) * 0.25f;
                q.color = GetColorFromValue(avgHeightNorm, 0.85f);

                if (q.visible) quads.push_back(q);
            }
        }

        // Depth sort back-to-front
        std::sort(quads.begin(), quads.end(), [](const Quad3D& a, const Quad3D& b) {
            return a.avgZ > b.avgZ;
        });

        // Rasterize depth-sorted quads
        for (const auto& q : quads) {
            if (mode == GraphMode::Surface3D) {
                // Shaded quad with subtle dark wireframe edge
                drawList->AddQuadFilled(q.s[0], q.s[1], q.s[2], q.s[3], q.color);
                drawList->AddQuad(q.s[0], q.s[1], q.s[2], q.s[3], ImGui::GetColorU32(ImVec4(0, 0, 0, 0.35f)), 1.0f);
            } else {
                // Wireframe mode
                drawList->AddQuad(q.s[0], q.s[1], q.s[2], q.s[3], q.color, 1.5f);
            }
        }
    }

    // -------------------------------------------------------------------------
    // 3. Render 3D Point Cloud & Altitude Drop-Lines
    // -------------------------------------------------------------------------
    if (mode == GraphMode::PointCloud3D || (mode == GraphMode::Surface3D && showPointsOnSurface)) {
        float spanX = std::max(0.0001f, maxX - minX);
        float spanY = std::max(0.0001f, maxY - minY);
        float spanZ = std::max(0.0001f, maxZ - minZ);

        struct PointProj {
            ImVec2 screenPos;
            ImVec2 screenFloorPos;
            float zCam;
            ImU32 color;
            bool visible;
            std::string label;
        };
        std::vector<PointProj> projPoints;
        projPoints.reserve(points.size());

        for (const auto& pt : points) {
            float nx = -1.0f + 2.0f * ((pt.x - minX) / spanX);
            float ny = -1.0f + 2.0f * ((pt.z - minZ) / spanZ); // Y-axis in 3D is altitude
            float nz = -1.0f + 2.0f * ((pt.y - minY) / spanY);

            Vec3 p(nx, ny, nz);
            Vec3 pFloor(nx, -1.0f, nz);

            Vec3 r, rFloor;
            bool vis1, vis2;
            ImVec2 s = Project(p, r, vis1);
            ImVec2 sFloor = Project(pFloor, rFloor, vis2);

            if (vis1) {
                PointProj pj;
                pj.screenPos = s;
                pj.screenFloorPos = sFloor;
                pj.zCam = r.z;
                pj.color = GetColorFromValue((pt.z - minZ) / spanZ, 1.0f);
                pj.visible = vis1;
                pj.label = pt.label;
                projPoints.push_back(pj);
            }
        }

        // Sort back-to-front
        std::sort(projPoints.begin(), projPoints.end(), [](const PointProj& a, const PointProj& b) {
            return a.zCam > b.zCam;
        });

        for (const auto& pj : projPoints) {
            if (showDropLines && mode == GraphMode::PointCloud3D) {
                // Drop-line to floor
                drawList->AddLine(pj.screenPos, pj.screenFloorPos, ImGui::GetColorU32(ImVec4(0.2f, 0.4f, 0.3f, 0.4f)), 1.0f);
                drawList->AddCircleFilled(pj.screenFloorPos, 2.0f, ImGui::GetColorU32(ImVec4(0.2f, 0.4f, 0.3f, 0.6f)));
            }
            // 3D Point sphere
            float radius = (mode == GraphMode::PointCloud3D) ? 4.0f : 2.5f;
            drawList->AddCircleFilled(pj.screenPos, radius, pj.color);
            drawList->AddCircle(pj.screenPos, radius, ImGui::GetColorU32(ImVec4(0.0f, 0.0f, 0.0f, 0.8f)), 8, 1.0f);
        }
    }

    // -------------------------------------------------------------------------
    // 4. Render 3D Coordinate Axes (Red X, Green Y, Blue Z with Arrows & Labels)
    // -------------------------------------------------------------------------
    if (showAxes) {
        Vec3 origin(-1.0f, -1.0f, -1.0f);
        Vec3 axisX(0.8f, -1.0f, -1.0f);
        Vec3 axisY(-1.0f, 0.8f, -1.0f);
        Vec3 axisZ(-1.0f, -1.0f, 0.8f);

        Vec3 r0, rX, rY, rZ;
        bool v0, vX, vY, vZ;
        ImVec2 s0 = Project(origin, r0, v0);
        ImVec2 sX = Project(axisX, rX, vX);
        ImVec2 sY = Project(axisY, rY, vY);
        ImVec2 sZ = Project(axisZ, rZ, vZ);

        if (v0 && vX) {
            // RED X-AXIS
            ImU32 colX = ImGui::GetColorU32(ImVec4(1.0f, 0.25f, 0.25f, 1.0f));
            drawList->AddLine(s0, sX, colX, 3.0f);
            drawList->AddCircleFilled(sX, 4.0f, colX);
            std::string textX = "[+X] " + labelX;
            drawList->AddText(ImVec2(sX.x + 8.0f, sX.y - 8.0f), colX, textX.c_str());
        }

        if (v0 && vY) {
            // GREEN Y-AXIS (Altitude/Z-metric)
            ImU32 colY = ImGui::GetColorU32(ImVec4(0.25f, 1.0f, 0.45f, 1.0f));
            drawList->AddLine(s0, sY, colY, 3.0f);
            drawList->AddCircleFilled(sY, 4.0f, colY);
            std::string textY = "[+Y/ALT] " + labelZ;
            drawList->AddText(ImVec2(sY.x + 8.0f, sY.y - 8.0f), colY, textY.c_str());
        }

        if (v0 && vZ) {
            // BLUE Z-AXIS (Depth/Y-metric)
            ImU32 colZ = ImGui::GetColorU32(ImVec4(0.25f, 0.65f, 1.0f, 1.0f));
            drawList->AddLine(s0, sZ, colZ, 3.0f);
            drawList->AddCircleFilled(sZ, 4.0f, colZ);
            std::string textZ = "[+Z] " + labelY;
            drawList->AddText(ImVec2(sZ.x + 8.0f, sZ.y - 8.0f), colZ, textZ.c_str());
        }
    }

    // -------------------------------------------------------------------------
    // 5. In-Viewport 3D Telemetry HUD
    // -------------------------------------------------------------------------
    std::ostringstream ssHUD;
    ssHUD << "3D ORBIT CAMERA // YAW: " << std::fixed << std::setprecision(1) << yaw 
          << " deg | PITCH: " << pitch << " deg | ZOOM: " << distance 
          << "x | DENSITY: " << points.size() << " PTS";
    drawList->AddText(ImVec2(canvasPos.x + 12.0f, canvasPos.y + 10.0f), ImGui::GetColorU32(ImVec4(0.0f, 0.95f, 0.45f, 1.0f)), ssHUD.str().c_str());

    // Color bar legend on right side
    float barX = canvasPos.x + canvasSize.x - 30.0f;
    float barY0 = canvasPos.y + 40.0f;
    float barHeight = 160.0f;
    for (int k = 0; k < 60; ++k) {
        float t0 = (float)k / 60.0f;
        float t1 = (float)(k + 1) / 60.0f;
        ImU32 c = GetColorFromValue(1.0f - t0, 1.0f);
        drawList->AddRectFilled(
            ImVec2(barX, barY0 + t0 * barHeight),
            ImVec2(barX + 12.0f, barY0 + t1 * barHeight),
            c
        );
    }
    drawList->AddRect(ImVec2(barX, barY0), ImVec2(barX + 12.0f, barY0 + barHeight), ImGui::GetColorU32(ImVec4(0.4f, 0.6f, 0.4f, 0.8f)));
    drawList->AddText(ImVec2(barX - 48.0f, barY0), ImGui::GetColorU32(ImVec4(1, 1, 1, 1)), "MAX");
    drawList->AddText(ImVec2(barX - 48.0f, barY0 + barHeight - 14.0f), ImGui::GetColorU32(ImVec4(1, 1, 1, 1)), "MIN");
}

static void DrawNeonAreaGradientMesh(ImDrawList* drawList, const ImVec2* pts, size_t count, float bottomY, ImU32 colTop, ImU32 colBottom) {
    if (count < 2) return;

    size_t numSegments = count - 1;
    drawList->PrimReserve((int)numSegments * 6, (int)numSegments * 4);

    ImDrawVert* vtx = drawList->_VtxWritePtr;
    ImDrawIdx* idx = drawList->_IdxWritePtr;
    ImDrawIdx vtxIdx = (ImDrawIdx)drawList->_VtxCurrentIdx;

    for (size_t i = 0; i < numSegments; ++i) {
        ImVec2 p0 = pts[i];
        ImVec2 p1 = pts[i + 1];
        ImVec2 b0(p0.x, bottomY);
        ImVec2 b1(p1.x, bottomY);

        vtx[0].pos = p0; vtx[0].uv = ImVec2(0, 0); vtx[0].col = colTop;
        vtx[1].pos = p1; vtx[1].uv = ImVec2(0, 0); vtx[1].col = colTop;
        vtx[2].pos = b1; vtx[2].uv = ImVec2(0, 0); vtx[2].col = colBottom;
        vtx[3].pos = b0; vtx[3].uv = ImVec2(0, 0); vtx[3].col = colBottom;

        idx[0] = vtxIdx;     idx[1] = (ImDrawIdx)(vtxIdx + 1); idx[2] = (ImDrawIdx)(vtxIdx + 2);
        idx[3] = vtxIdx;     idx[4] = (ImDrawIdx)(vtxIdx + 2); idx[5] = (ImDrawIdx)(vtxIdx + 3);

        vtx += 4;
        idx += 6;
        vtxIdx += 4;
    }

    drawList->_VtxWritePtr = vtx;
    drawList->_IdxWritePtr = idx;
    drawList->_VtxCurrentIdx = vtxIdx;
}

void GraphRenderer::Render2DHighRes(ImDrawList* drawList, ImVec2 canvasPos, ImVec2 canvasSize,
                                     const std::vector<DataPoint2D>& points,
                                     const std::string& labelX, const std::string& labelY,
                                     float minX, float maxX, float minY, float maxY,
                                     float deltaTime)
{
    // Background canvas
    drawList->AddRectFilled(canvasPos, ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y), ImGui::GetColorU32(ImVec4(0.005f, 0.015f, 0.008f, 1.0f)));
    drawList->AddRect(canvasPos, ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y), ImGui::GetColorU32(ImVec4(0.12f, 0.22f, 0.14f, 1.0f)));

    if (points.empty()) {
        drawList->AddText(ImVec2(canvasPos.x + canvasSize.x * 0.4f, canvasPos.y + canvasSize.y * 0.45f),
                          ImGui::GetColorU32(ImVec4(0.6f, 0.6f, 0.6f, 1.0f)), "NO 2D DATA POINTS EXTRACTED");
        return;
    }

    float padLeft = 70.0f;
    float padRight = 30.0f;
    float padTop = 38.0f;
    float padBottom = showMinimap ? 75.0f : 45.0f;

    ImVec2 plotMin(canvasPos.x + padLeft, canvasPos.y + padTop);
    ImVec2 plotMax(canvasPos.x + canvasSize.x - padRight, canvasPos.y + canvasSize.y - padBottom);
    float plotWidth = std::max(50.0f, plotMax.x - plotMin.x);
    float plotHeight = std::max(50.0f, plotMax.y - plotMin.y);

    ImGuiIO& io = ImGui::GetIO();
    bool isHoveredPlot = ImGui::IsMouseHoveringRect(plotMin, plotMax);

    // -------------------------------------------------------------------------
    // 1. Mouse Interaction: Focus Zoom & Horizontal Pan
    // -------------------------------------------------------------------------
    if (isHoveredPlot) {
        // Focus-centered zoom
        if (io.MouseWheel != 0.0f) {
            float mouseNormX = std::clamp((io.MousePos.x - plotMin.x) / plotWidth, 0.0f, 1.0f);
            float worldNormX = panOffsetX + mouseNormX / zoomLevelX;

            float zoomFactor = (io.MouseWheel > 0.0f) ? 1.35f : (1.0f / 1.35f);
            float oldZoom = zoomLevelX;
            zoomLevelX = std::clamp(zoomLevelX * zoomFactor, 1.0f, 10000.0f);

            panOffsetX = std::clamp(worldNormX - mouseNormX / zoomLevelX, 0.0f, std::max(0.0f, 1.0f - 1.0f / zoomLevelX));
        }

        // Mouse Drag to Pan
        if (ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1)) {
            m_isDragging2D = true;
            m_lastMousePos2D = io.MousePos;
        }
    }

    if (m_isDragging2D) {
        if (ImGui::IsMouseDown(0) || ImGui::IsMouseDown(1)) {
            float dx = io.MousePos.x - m_lastMousePos2D.x;
            panOffsetX -= (dx / plotWidth) / zoomLevelX;
            panOffsetX = std::clamp(panOffsetX, 0.0f, (std::max)(0.0f, 1.0f - 1.0f / zoomLevelX));
            m_lastMousePos2D = io.MousePos;
        } else {
            m_isDragging2D = false;
        }
    }

    // -------------------------------------------------------------------------
    // 2. Visible Range Calculation & Dynamic LOD
    // -------------------------------------------------------------------------
    size_t totalPoints = points.size();
    float viewFrac = 1.0f / zoomLevelX;
    float startFrac = panOffsetX;
    float endFrac = std::clamp(panOffsetX + viewFrac, 0.0f, 1.0f);

    size_t idx0 = (size_t)std::clamp((int64_t)(startFrac * (totalPoints - 1)), (int64_t)0, (int64_t)(totalPoints - 1));
    size_t idx1 = (size_t)std::clamp((int64_t)(endFrac * (totalPoints - 1)), (int64_t)idx0, (int64_t)(totalPoints - 1));
    if (idx1 <= idx0) idx1 = (std::min)(idx0 + 1, totalPoints - 1);

    size_t visibleCount = idx1 - idx0 + 1;
    activeVisiblePoints = visibleCount;

    // Calculate visible Y bounds for auto-scale
    float visMinY = 1e9f;
    float visMaxY = -1e9f;
    size_t scanStep = (visibleCount > 2000) ? (visibleCount / 2000) : 1;
    for (size_t i = idx0; i <= idx1; i += scanStep) {
        float y = points[i].y;
        if (y < visMinY) visMinY = y;
        if (y > visMaxY) visMaxY = y;
    }
    if (visMinY > visMaxY) { visMinY = minY; visMaxY = maxY; }
    if (std::abs(visMaxY - visMinY) < 0.0001f) { visMinY -= 1.0f; visMaxY += 1.0f; }

    float spanY = visMaxY - visMinY;

    // -------------------------------------------------------------------------
    // 3. Grid Lines & Axis Scales
    // -------------------------------------------------------------------------
    drawList->AddRectFilled(plotMin, plotMax, ImGui::GetColorU32(ImVec4(0.015f, 0.035f, 0.02f, 1.0f)));
    drawList->AddRect(plotMin, plotMax, ImGui::GetColorU32(ImVec4(0.20f, 0.36f, 0.22f, 0.9f)));

    int gridSteps = std::clamp(gridStepCount, 3, 10);
    for (int s = 0; s <= gridSteps; ++s) {
        float t = (float)s / gridSteps;
        float y = plotMin.y + (1.0f - t) * plotHeight;
        float valY = visMinY + t * spanY;

        drawList->AddLine(ImVec2(plotMin.x, y), ImVec2(plotMax.x, y), ImGui::GetColorU32(ImVec4(0.12f, 0.18f, 0.13f, 0.6f)));

        if (showScaleNumbers) {
            std::string strY = FormatTickNumber(valY);
            drawList->AddText(ImVec2(plotMin.x - 62.0f, y - 6.0f), ImGui::GetColorU32(ImVec4(0.65f, 0.88f, 0.72f, 0.85f)), strY.c_str());
        }
    }

    for (int s = 0; s <= gridSteps; ++s) {
        float t = (float)s / gridSteps;
        float x = plotMin.x + t * plotWidth;
        drawList->AddLine(ImVec2(x, plotMin.y), ImVec2(x, plotMax.y), ImGui::GetColorU32(ImVec4(0.12f, 0.18f, 0.13f, 0.6f)));

        if (showScaleNumbers && visibleCount > 0) {
            size_t sampleIdx = idx0 + (size_t)(t * (visibleCount - 1));
            if (sampleIdx < totalPoints) {
                std::string strX = points[sampleIdx].label.empty() ? FormatTickNumber(points[sampleIdx].x) : points[sampleIdx].label;
                if (strX.size() > 10) strX = strX.substr(0, 10);
                drawList->AddText(ImVec2(x - 18.0f, plotMax.y + 5.0f), ImGui::GetColorU32(ImVec4(0.65f, 0.88f, 0.72f, 0.85f)), strX.c_str());
            }
        }
    }

    // -------------------------------------------------------------------------
    // 4. Dynamic LOD Data Rendering (Zero-Ray Vertical Quad-Strip Gradient Area)
    // -------------------------------------------------------------------------
    ImU32 lineColor = ImGui::GetColorU32(ImVec4(0.00f, 0.95f, 0.45f, 1.0f));
    ImU32 areaColorTop = ImGui::GetColorU32(ImVec4(0.00f, 0.95f, 0.45f, 0.26f));
    ImU32 areaColorBottom = ImGui::GetColorU32(ImVec4(0.00f, 0.95f, 0.45f, 0.02f));
    ImU32 ribbonColor = ImGui::GetColorU32(ImVec4(0.00f, 0.90f, 0.50f, 0.75f));

    // Dynamic LOD Decision
    if (visibleCount <= (size_t)(plotWidth * 2.0f)) {
        // ---------------------------------------------------------------------
        // LOD Level 0: 1:1 High-Resolution Vector Rendering
        // ---------------------------------------------------------------------
        activeLodRatio = 1.0f;
        activeLodStageText = "LOD 1:1 (RAW HIGH-RES TICK DETAIL)";

        std::vector<ImVec2> screenPts;
        screenPts.reserve(visibleCount);

        for (size_t i = idx0; i <= idx1; ++i) {
            float u = (visibleCount > 1) ? (float)(i - idx0) / (visibleCount - 1) : 0.0f;
            float px = plotMin.x + u * plotWidth;
            float ny = std::clamp((points[i].y - visMinY) / spanY, 0.0f, 1.0f);
            float py = plotMax.y - ny * plotHeight;
            screenPts.emplace_back(px, py);
        }

        // Beautiful Cyberpunk Neon Vertical Gradient Area Fill (Strictly Vertical - Zero Diagonal Fan Rays!)
        if (showAreaFill && screenPts.size() >= 2) {
            DrawNeonAreaGradientMesh(drawList, screenPts.data(), screenPts.size(), plotMax.y, areaColorTop, areaColorBottom);
        }

        // Draw Line Segments
        for (size_t i = 0; i < screenPts.size() - 1; ++i) {
            drawList->AddLine(screenPts[i], screenPts[i + 1], lineColor, 2.0f);
        }

        // Draw Vertex Circles if zoomed in close (<200 points)
        if (visibleCount < 200) {
            for (const auto& pt : screenPts) {
                drawList->AddCircleFilled(pt, 3.5f, lineColor);
                drawList->AddCircle(pt, 3.5f, ImGui::GetColorU32(ImVec4(0, 0, 0, 0.9f)), 8, 1.0f);
            }
        }
    } else {
        // ---------------------------------------------------------------------
        // LOD Level 1..K: Min-Max Bucket Decimation (60 FPS Ultra-Fast Sweep)
        // ---------------------------------------------------------------------
        int numBuckets = (int)plotWidth;
        activeLodRatio = (float)visibleCount / (float)numBuckets;
        activeLodStageText = "LOD 1:" + std::to_string((int)activeLodRatio) + " (MIN-MAX DECIMATION | 60 FPS)";

        std::vector<ImVec2> centerCurve;
        centerCurve.reserve(numBuckets);

        for (int b = 0; b < numBuckets; ++b) {
            size_t bStart = idx0 + (size_t)((b * visibleCount) / numBuckets);
            size_t bEnd = idx0 + (size_t)(((b + 1) * visibleCount) / numBuckets);
            if (bEnd > idx1 + 1) bEnd = idx1 + 1;
            if (bStart >= bEnd) continue;

            float bMin = 1e9f, bMax = -1e9f;
            float bFirst = points[bStart].y;
            float bLast = points[bEnd - 1].y;

            for (size_t k = bStart; k < bEnd; ++k) {
                float v = points[k].y;
                if (v < bMin) bMin = v;
                if (v > bMax) bMax = v;
            }

            float bx = plotMin.x + b;
            float nyMin = std::clamp((bMin - visMinY) / spanY, 0.0f, 1.0f);
            float nyMax = std::clamp((bMax - visMinY) / spanY, 0.0f, 1.0f);
            float pyMin = plotMax.y - nyMin * plotHeight;
            float pyMax = plotMax.y - nyMax * plotHeight;

            // Draw Min-Max vertical price/value ribbon
            drawList->AddLine(ImVec2(bx, pyMin), ImVec2(bx, pyMax), ribbonColor, 1.5f);

            // Center connecting line
            float avgY = (bFirst + bLast) * 0.5f;
            float nyAvg = std::clamp((avgY - visMinY) / spanY, 0.0f, 1.0f);
            centerCurve.emplace_back(bx, plotMax.y - nyAvg * plotHeight);
        }

        // Beautiful Cyberpunk Neon Vertical Gradient Area Fill (Strictly Vertical - Zero Diagonal Fan Rays!)
        if (showAreaFill && centerCurve.size() >= 2) {
            DrawNeonAreaGradientMesh(drawList, centerCurve.data(), centerCurve.size(), plotMax.y, areaColorTop, areaColorBottom);
        }

        // Draw Center Trendline
        for (size_t i = 0; i < centerCurve.size() - 1; ++i) {
            drawList->AddLine(centerCurve[i], centerCurve[i + 1], lineColor, 1.5f);
        }
    }

    // -------------------------------------------------------------------------
    // 5. Interactive Crosshair & Hover Tooltip
    // -------------------------------------------------------------------------
    if (isHoveredPlot && showCrosshair) {
        ImVec2 m = io.MousePos;

        // Vertical & Horizontal Dashed Crosshair Lines
        ImU32 crossColor = ImGui::GetColorU32(ImVec4(0.35f, 0.85f, 0.45f, 0.7f));
        drawList->AddLine(ImVec2(m.x, plotMin.y), ImVec2(m.x, plotMax.y), crossColor, 1.0f);
        drawList->AddLine(ImVec2(plotMin.x, m.y), ImVec2(plotMax.x, m.y), crossColor, 1.0f);

        // Find closest point to mouse X
        float mouseU = std::clamp((m.x - plotMin.x) / plotWidth, 0.0f, 1.0f);
        size_t hoverIdx = idx0 + (size_t)(mouseU * (visibleCount - 1));
        if (hoverIdx < totalPoints) {
            const auto& pt = points[hoverIdx];
            float ny = std::clamp((pt.y - visMinY) / spanY, 0.0f, 1.0f);
            ImVec2 hoverPt(m.x, plotMax.y - ny * plotHeight);

            // Glowing target dot
            drawList->AddCircleFilled(hoverPt, 5.0f, ImGui::GetColorU32(ImVec4(1.0f, 0.95f, 0.2f, 1.0f)));
            drawList->AddCircle(hoverPt, 8.0f, ImGui::GetColorU32(ImVec4(1.0f, 0.95f, 0.2f, 0.6f)), 12, 1.5f);

            // Y-Axis Value Badge
            std::string badgeY = FormatTickNumber(pt.y);
            ImVec2 badgeYSize = ImGui::CalcTextSize(badgeY.c_str());
            drawList->AddRectFilled(ImVec2(plotMin.x - badgeYSize.x - 12.0f, hoverPt.y - 10.0f),
                                    ImVec2(plotMin.x - 2.0f, hoverPt.y + 10.0f),
                                    ImGui::GetColorU32(ImVec4(0.05f, 0.45f, 0.20f, 0.95f)), 3.0f);
            drawList->AddText(ImVec2(plotMin.x - badgeYSize.x - 7.0f, hoverPt.y - badgeYSize.y * 0.5f),
                              ImGui::GetColorU32(ImVec4(1, 1, 1, 1)), badgeY.c_str());

            // X-Axis Badge (Opaque background with glowing border so tick labels don't bleed through)
            std::string badgeX = pt.label.empty() ? ("#" + std::to_string(hoverIdx)) : pt.label;
            ImVec2 badgeXSize = ImGui::CalcTextSize(badgeX.c_str());
            float badgeX0 = std::clamp(m.x - badgeXSize.x * 0.5f - 6.0f, plotMin.x, plotMax.x - badgeXSize.x - 12.0f);
            float badgeX1 = badgeX0 + badgeXSize.x + 12.0f;
            
            drawList->AddRectFilled(ImVec2(badgeX0, plotMax.y + 2.0f),
                                    ImVec2(badgeX1, plotMax.y + 22.0f),
                                    ImGui::GetColorU32(ImVec4(0.00f, 0.28f, 0.12f, 1.0f)), 3.0f);
            drawList->AddRect(ImVec2(badgeX0, plotMax.y + 2.0f),
                              ImVec2(badgeX1, plotMax.y + 22.0f),
                              ImGui::GetColorU32(ImVec4(0.00f, 0.95f, 0.45f, 1.0f)), 3.0f);
            drawList->AddText(ImVec2(badgeX0 + 6.0f, plotMax.y + 4.0f),
                              ImGui::GetColorU32(ImVec4(1, 1, 1, 1)), badgeX.c_str());

            // Floating Tooltip HUD Card
            char hudBuf[256];
            snprintf(hudBuf, sizeof(hudBuf), "RECORD: %s | X: %s | Y [%s]: %s",
                     pt.label.c_str(), FormatTickNumber(pt.x).c_str(), labelY.c_str(), FormatTickNumber(pt.y).c_str());
            
            ImVec2 hudSize = ImGui::CalcTextSize(hudBuf);
            ImVec2 hudPos(m.x + 15.0f, m.y - 35.0f);
            if (hudPos.x + hudSize.x + 16.0f > plotMax.x) hudPos.x = m.x - hudSize.x - 20.0f;
            if (hudPos.y < plotMin.y) hudPos.y = m.y + 15.0f;

            drawList->AddRectFilled(ImVec2(hudPos.x - 6.0f, hudPos.y - 4.0f),
                                    ImVec2(hudPos.x + hudSize.x + 6.0f, hudPos.y + hudSize.y + 4.0f),
                                    ImGui::GetColorU32(ImVec4(0.01f, 0.12f, 0.05f, 0.98f)), 4.0f);
            drawList->AddRect(ImVec2(hudPos.x - 6.0f, hudPos.y - 4.0f),
                              ImVec2(hudPos.x + hudSize.x + 6.0f, hudPos.y + hudSize.y + 4.0f),
                              ImGui::GetColorU32(ImVec4(0.0f, 0.95f, 0.45f, 1.0f)), 4.0f);
            drawList->AddText(hudPos, ImGui::GetColorU32(ImVec4(0.18f, 1.0f, 0.6f, 1.0f)), hudBuf);
        }
    }

    // -------------------------------------------------------------------------
    // 6. Minimap Timeline Navigator Bar
    // -------------------------------------------------------------------------
    if (showMinimap) {
        ImVec2 miniMin(plotMin.x, canvasPos.y + canvasSize.y - 30.0f);
        ImVec2 miniMax(plotMax.x, canvasPos.y + canvasSize.y - 10.0f);
        float miniWidth = miniMax.x - miniMin.x;
        float miniHeight = miniMax.y - miniMin.y;

        drawList->AddRectFilled(miniMin, miniMax, ImGui::GetColorU32(ImVec4(0.01f, 0.025f, 0.012f, 1.0f)));
        drawList->AddRect(miniMin, miniMax, ImGui::GetColorU32(ImVec4(0.15f, 0.25f, 0.16f, 0.8f)));

        // Downsampled dataset silhouette
        size_t miniSteps = (size_t)miniWidth;
        for (size_t s = 0; s < miniSteps; s += 2) {
            size_t pIdx = (s * totalPoints) / miniSteps;
            if (pIdx < totalPoints) {
                float ny = std::clamp((points[pIdx].y - minY) / (std::max)(0.0001f, maxY - minY), 0.0f, 1.0f);
                float mx = miniMin.x + s;
                float my = miniMax.y - ny * miniHeight;
                drawList->AddLine(ImVec2(mx, my), ImVec2(mx, miniMax.y), ImGui::GetColorU32(ImVec4(0.0f, 0.45f, 0.25f, 0.4f)), 2.0f);
            }
        }

        // Highlighted Viewport Window Box
        float boxX0 = miniMin.x + panOffsetX * miniWidth;
        float boxX1 = boxX0 + (1.0f / zoomLevelX) * miniWidth;
        boxX1 = std::clamp(boxX1, boxX0 + 8.0f, miniMax.x);

        drawList->AddRectFilled(ImVec2(boxX0, miniMin.y), ImVec2(boxX1, miniMax.y), ImGui::GetColorU32(ImVec4(0.0f, 0.95f, 0.45f, 0.25f)));
        drawList->AddRect(ImVec2(boxX0, miniMin.y), ImVec2(boxX1, miniMax.y), ImGui::GetColorU32(ImVec4(0.0f, 0.95f, 0.45f, 0.9f)), 2.0f);

        // Minimap drag interaction
        bool isHoveredMini = ImGui::IsMouseHoveringRect(miniMin, miniMax);
        if (isHoveredMini && ImGui::IsMouseClicked(0)) {
            m_isDraggingMinimap = true;
        }
        if (m_isDraggingMinimap) {
            if (ImGui::IsMouseDown(0)) {
                float clickFrac = (io.MousePos.x - miniMin.x) / miniWidth;
                panOffsetX = std::clamp(clickFrac - 0.5f / zoomLevelX, 0.0f, (std::max)(0.0f, 1.0f - 1.0f / zoomLevelX));
            } else {
                m_isDraggingMinimap = false;
            }
        }
    }

    // -------------------------------------------------------------------------
    // 7. Top HUD Telemetry Banner
    // -------------------------------------------------------------------------
    char topHudBuf[256];
    snprintf(topHudBuf, sizeof(topHudBuf),
             "📈 2D HIGH-RES CHART // ZOOM: %.1fx | VISIBLE: %zu / %zu PTS | %s",
             zoomLevelX, visibleCount, totalPoints, activeLodStageText.c_str());
    drawList->AddText(ImVec2(canvasPos.x + 12.0f, canvasPos.y + 10.0f),
                      ImGui::GetColorU32(ImVec4(0.0f, 0.95f, 0.45f, 1.0f)), topHudBuf);
}

void GraphRenderer::Render2D(ImDrawList* drawList, ImVec2 canvasPos, ImVec2 canvasSize,
                            const std::vector<DataPoint3D>& points,
                            const std::string& labelX, const std::string& labelY,
                            float minX, float maxX, float minY, float maxY)
{
    std::vector<DataPoint2D> pts2D;
    pts2D.reserve(points.size());
    for (const auto& p : points) {
        pts2D.push_back({ p.x, p.y, p.label });
    }
    Render2DHighRes(drawList, canvasPos, canvasSize, pts2D, labelX, labelY, minX, maxX, minY, maxY, 0.016f);
}

