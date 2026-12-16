#pragma once

#include <cstdint>
#include <vector>

#include "sourcecommands.h"

struct Point3D { double x, y, z; };

struct Point2D
{
    int x;
    int y;
};

class SyntheticVideoGenerator
{
public:
    explicit SyntheticVideoGenerator(const SourceConfig& config);
    // BGR, tightly packed. The caller owns the buffer and the clock.
    void generateFrame(std::vector<std::uint8_t>& frame, double deltaTime);

private:
    int m_width;
    int m_height;

    double m_cubeSpeed;
    double m_backgroundSpeed;

    double m_cubeAngle = 0.0;
    double m_backgroundOffset = 0.0;

    std::vector<std::uint8_t> m_frameBackground;

    void setPixel(std::vector<uint8_t>& frame, int x, int y, uint8_t b, uint8_t g, uint8_t r);
    void initializeBackground(double initialOffset = 0);
    void drawBackground(std::vector<std::uint8_t>& frame, double deltaTime);
    void drawCube(std::vector<uint8_t> &frame, double deltaTime);
    void drawLine(std::vector<uint8_t> &frame, const Point2D &start, const Point2D &end);
    Point3D rotatePoint(const Point3D& point, double angle);
    Point2D project(const Point3D& point);
    Point3D m_cubePosition{0.0, 0.0, 5.0};
    Point3D m_cubeVertices[8] =
    {
        {-1.0, -1.0, -1.0},
        { 1.0, -1.0, -1.0},
        { 1.0,  1.0, -1.0},
        {-1.0,  1.0, -1.0},

        {-1.0, -1.0,  1.0},
        { 1.0, -1.0,  1.0},
        { 1.0,  1.0,  1.0},
        {-1.0,  1.0,  1.0}
    };
};
