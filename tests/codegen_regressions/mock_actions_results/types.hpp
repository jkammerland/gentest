#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace fixture {

struct Token {
    explicit Token(int value) : value(value) {}
    int value = 0;
};

struct Job {
    int id = 0;
};

struct Buf {
    explicit Buf(int size) : size(size) {}
    Buf(Buf &&other) noexcept : size(other.size) { other.size = -1; }
    Buf &operator=(Buf &&) = delete;
    int  size              = 0;
};

struct Shape {
    int  width  = 0;
    int  height = 0;
    int  area() const { return width * height; }
    void widen() { ++width; }
};

// Copies share one text, so two results are independent only when each is built from the text.
struct Document {
    Document(const char *text) : text(std::make_shared<std::string>(text)) {}
    std::shared_ptr<std::string> text;
};

// Holds a view next to an object that is not trivially copyable.
struct Lookup {
    Lookup(std::string_view value) : value(value) {}
    std::string_view value;
    std::string      error;
};

// Reads a fixed number of characters.
struct Key {
    Key(const char *raw) : bytes(raw, raw + 4) {}
    std::vector<char> bytes;
};

struct Factory {
    virtual ~Factory()                                                                              = default;
    virtual Token                                          make_token()                             = 0; // not default-constructible
    virtual std::unique_ptr<Job>                           make_job()                               = 0; // move-only
    virtual std::vector<std::unique_ptr<Job>>              make_jobs()                              = 0;
    virtual std::vector<std::vector<std::unique_ptr<Job>>> make_batches()                           = 0;
    virtual std::vector<int>                               numbers()                                = 0;
    virtual const int                                     &value()                                  = 0;
    virtual int                                            next()                                   = 0;
    virtual bool                                           parse(const std::string &text, int &out) = 0;
    virtual void                                           consume(Buf &&buffer)                    = 0;
    virtual void                                           submit(std::unique_ptr<Job> job)         = 0;
    virtual int                                           &slot()                                   = 0;
    virtual std::string                                    title()                                  = 0;
    virtual std::filesystem::path                          location()                               = 0;
    virtual int                                            measure(const Shape &shape)              = 0;
    virtual void                                           resize(Shape &shape)                     = 0;
    virtual Document                                       document()                               = 0;
    virtual std::optional<std::string_view>                nickname()                               = 0;
    virtual Lookup                                         lookup()                                 = 0;
    virtual std::variant<std::string_view, std::string>    choice()                                 = 0;
    virtual Key                                            key()                                    = 0;
};

} // namespace fixture
