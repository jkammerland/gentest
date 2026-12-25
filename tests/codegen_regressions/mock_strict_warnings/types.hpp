#pragma once

namespace fixture {

struct Store {
    virtual ~Store() = default;
    [[deprecated("call put()")]] virtual int write(int value) { return value; }
};

// The mock names Store::write as well.
struct FileStore : Store {
    int write(int value) override { return value + 1; }
};

struct Journal {
    virtual ~Journal()                                         = default;
    [[deprecated("call put()")]] virtual int append(int value) = 0;
    virtual int                              put(int value)    = 0;
};

#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif

struct [[deprecated("derive from Device")]] LegacyDevice {
    virtual ~LegacyDevice() = default;
    virtual int id() const { return 0; }
    virtual int reset() { return 0; }
};
struct Device : LegacyDevice {
    int id() const override { return 1; }
};

#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

#if defined(__clang__) || (defined(__GNUC__) && __GNUC__ >= 12)
#define FIXTURE_UNAVAILABLE __attribute__((unavailable))
#else
#define FIXTURE_UNAVAILABLE
#endif

struct Volume {
    virtual ~Volume() = default;
    FIXTURE_UNAVAILABLE virtual int format(int size) { return size; }
};

// Naming either unavailable method is an error in every build.
struct Disk : Volume {
    int                             format(int size) override { return size + 1; }
    FIXTURE_UNAVAILABLE virtual int erase(int size) final { return size; }
    template <class T> int          copy(T size) { return static_cast<int>(size); }
};

#undef FIXTURE_UNAVAILABLE

// Only a derived class destroys an Observer, so its destructor is not virtual.
struct Observer {
    virtual void notify(int value) = 0;

  protected:
    ~Observer() = default;
    virtual int filter(int value) { return value; }
};
struct Subscription : Observer {
    virtual ~Subscription() = default;
    void notify(int value) override { last = filter(value); }
    int  last = 0;
};

} // namespace fixture

// Clang and GCC get the same setting on the command line. Here it leaves out
// the system headers.
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(error : 4996)
#endif
