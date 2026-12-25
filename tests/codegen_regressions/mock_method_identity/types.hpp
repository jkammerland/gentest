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

struct Circle {};
struct Square {};

struct Visitor {
    virtual ~Visitor() = default;
    virtual int visit(const Circle &) { return 1; }
    virtual int visit(const Square &) { return 2; }
    int         run_hook(int value) { return hook(value); }

  protected:
    virtual int hook(int value) { return value; }
    virtual int hook(long value) { return static_cast<int>(value) + 1; }
};

// Overriding one overload hides the other. The mock still intercepts both.
struct CircleVisitor : Visitor {
    int visit(const Circle &) override { return 10; }

  protected:
    int hook(long value) override { return static_cast<int>(value) + 2; }
};

struct Reader {
    virtual ~Reader()          = default;
    virtual int  size()        = 0;
    virtual void close()       = 0;
    virtual int  seek(int pos) = 0;
};

struct Writer {
    virtual ~Writer()             = default;
    virtual void close() noexcept = 0;
    virtual int  seek(long pos)   = 0;
    virtual int  write(int value) = 0;
};

// close() overrides both bases with one member. seek() is ambiguous.
struct ReadWriter : Reader, Writer {};

struct Shape {
    virtual ~Shape() = default;
    int sides        = 0;
};
struct Polygon : Shape {};

struct ShapeFactory {
    virtual ~ShapeFactory()              = default;
    virtual Shape *make(int sides) const = 0;
};
struct PolygonFactory {
    virtual ~PolygonFactory()              = default;
    virtual Polygon *make(int sides) const = 0;
};
struct Factory : ShapeFactory, PolygonFactory {};

struct Logger {
    virtual ~Logger()                            = default;
    virtual int            log(const char *text) = 0;
    virtual int            level() const         = 0;
    template <class T> int log(const T &value) { return static_cast<int>(value); }
    template <class T> int level() const { return static_cast<int>(sizeof(T)); }
};

struct Door {
    virtual ~Door()     = default;
    virtual int open()  = 0;
    virtual int close() = 0;
    int         knock() { return 7; }
};

// Overrides open(), declares close() final and inherits a non-virtual method.
class FrontDoor : public Door {
    struct Key {};

  public:
    int                    open() override { return 1; }
    int                    close() final { return 2; }
    virtual int            unlock(const Key *) final { return 4; }
    template <class T> int lock(T) { return 3; }
};

struct Bell {
    static int ring(int times = 1) { return times; }
};

// A cast that selects one of these overloads can omit noexcept.
struct Valve {
    virtual ~Valve() = default;
    virtual int turn(int steps) const noexcept { return steps; }
    virtual int turn(long steps) const noexcept { return static_cast<int>(steps); }
    int         flush(int liters) noexcept { return liters; }
    int         flush(long liters) noexcept { return static_cast<int>(liters); }
    static int  limit(int size) noexcept { return size; }
    static int  limit(long size) noexcept { return static_cast<int>(size); }
};

struct Alarm {
    virtual ~Alarm()      = default;
    virtual int trigger() = 0;
    virtual int silence() { return 5; }
};

// The public methods of Alarm are protected in SafeDoor.
struct SafeDoor : protected Alarm {
    virtual int   open() = 0;
    friend Alarm &alarm_of(SafeDoor &door) { return door; }
};

struct Keypad {
    virtual ~Keypad() = default;
    virtual int operator()(int code) { return code; }
    int         enter(int code) { return check(code); }
    int         check(char code) { return code; }

  protected:
    virtual int check(int code) { return code; }
};

// Users of VaultDoor cannot call the methods of its private bases. The mock
// overrides the virtual ones.
class VaultDoor : Alarm, Keypad {
  public:
    virtual int    open() = 0;
    friend Alarm  &alarm_of(VaultDoor &door) { return door; }
    friend Keypad &keypad_of(VaultDoor &door) { return door; }
};

struct Dial {
    virtual ~Dial() = default;
    int turn(int steps) { return steps; }
};

// The using-declaration keeps the overload of Dial, which the mock does not
// intercept.
struct FineDial : Dial {
    using Dial::turn;
    int turn(double angle) { return static_cast<int>(angle) + 1; }
};

} // namespace fixture
