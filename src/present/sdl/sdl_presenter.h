#pragma once
#include <memory>

#include "vrt/presenter.h"

namespace present::sdl {

std::unique_ptr<vrt::IPresenter> makeSdlPresenter();

}  // namespace present::sdl
