#pragma once

namespace fixture {

struct IReader {
    virtual ~IReader() = default;
    virtual int read() = 0;
};

struct IWriter {
    virtual ~IWriter()            = default;
    virtual void write(int value) = 0;
};

// read() and write() are the first virtual of their own base, so the member
// pointers &IStream::read and &IStream::write have the same representation.
struct IStream : IReader, IWriter {};

struct ILeft {
    virtual ~ILeft()   = default;
    virtual int left() = 0;
};

struct IRight {
    virtual ~IRight()   = default;
    virtual int right() = 0;
};

// Same representation and same signature; only the declaring class differs.
struct IBoth : ILeft, IRight {};

struct InheritedBase {
    virtual ~InheritedBase() = default;
    virtual int  inherited(int value) { return value + 1; }
    virtual long inherited(long value) { return value + 2; }
    virtual int  plain(int value) const noexcept { return value + 3; }
};

// A mock of this target dispatches methods it only inherits.
struct InheritedService : InheritedBase {
    virtual int visible(int value) = 0;
};

struct Right {
    virtual ~Right()             = default;
    virtual int read(long)       = 0;
    virtual int close() noexcept = 0;
};

struct Left {
    virtual ~Left()       = default;
    virtual int read(int) = 0;
    virtual int close()   = 0;
    virtual int open()    = 0;
    int         knock(int value) { return value; }
    int         inspect() const { return 1; }
};

struct Service : Left, Right {
    int                         open() override { return 7; }
    virtual int                 fixed(int value) final { return value; }
    template <class T> int      open(T value) noexcept { return value; }
    template <class T> static T scale(T value) { return value; }
};

struct Overloads {
    virtual ~Overloads()  = default;
    virtual int read(int) = 0;
    int         unused(int);
    virtual int value() noexcept = 0;
    int         unused();

    template <class T> int read(T *p) { return *p; }
    template <class T> int read(T value) { return value; }

    // Matching these signatures alone would accept operator= or a free function.
    Overloads &copy(const Overloads &) { return *this; }
    Overloads &replace(const Overloads &) { return *this; }
    static int first(int n) { return n; }
    static int second(int n) { return n + 1; }
};

struct NonAssignable {
    NonAssignable &operator=(const NonAssignable &) = delete;
    int            read() { return 1; }
    int            unused();
};

struct PartiallyOverridden : InheritedBase {
    int inherited(int value) override { return value; }
};

class Holder {
    struct Base {
        virtual ~Base()   = default;
        virtual int get() = 0;
    };

  public:
    struct Api : Base {};
};

struct Source {
    virtual ~Source()     = default;
    virtual int read(int) = 0;
};

struct Buffer : Source {
    int unused();

    // Taking the address of size<int> would instantiate an invalid body.
    template <class T> int size(T buffer) { return static_cast<int>(buffer.size()); }

    static int                    capacity(int n) { return n; }
    template <class T> static int length(T buffer) { return static_cast<int>(buffer.length()); }

  protected:
    template <class T> static int count(T buffer) { return static_cast<int>(buffer.size()); }
};

} // namespace fixture
