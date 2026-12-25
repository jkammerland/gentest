#pragma once

namespace clock_api {

struct Clock {
    virtual ~Clock()  = default;
    virtual int now() = 0;
};

} // namespace clock_api
