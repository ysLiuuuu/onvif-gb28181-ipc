#include "Camera.hpp"
#include "RockchipCamera.hpp"

class RockchipCamera;

std::unique_ptr<Camera> Camera::create(MPP_FORMAT format)
{
    if (format == RK_MPP) {
        return std::unique_ptr<Camera>(new RockchipCamera());
    }
    return nullptr;
}