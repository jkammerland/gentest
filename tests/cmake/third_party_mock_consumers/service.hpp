#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace fixture::third_party {

template <typename T> struct Identity {
    using type = T;
};

template <typename T> using Alias = typename Identity<T>::type;

namespace aliases {

using Text      = Alias<std::string>;
using OwnedInt  = Alias<std::unique_ptr<int>>;
using IntPair   = Alias<std::pair<int, int>>;
using PairBatch = Alias<std::vector<IntPair>>;

} // namespace aliases

template <typename T> struct NestedAlias {
    using type = typename Identity<Alias<T>>::type;
};

template <typename T> using DeepAlias = typename NestedAlias<T>::type;

struct Calculator {
    virtual ~Calculator()                         = default;
    virtual int         add(int lhs, int rhs)     = 0;
    virtual int         increment(int value = 41) = 0;
    virtual std::string name() const noexcept     = 0;
};

struct ResourceFactory {
    virtual ~ResourceFactory()                                   = default;
    virtual aliases::OwnedInt make(aliases::Text label)          = 0;
    virtual int              &value()                            = 0;
    virtual aliases::IntPair  combine(aliases::PairBatch values) = 0;
    virtual bool              consume(aliases::OwnedInt ptr)     = 0;
};

struct WorkflowBase {
    virtual ~WorkflowBase()                              = default;
    virtual int                      inherited(int seed) = 0;
    virtual DeepAlias<aliases::Text> label() const       = 0;
    virtual int                      cancel(const int)   = 0;
};

struct Cancellable {
    virtual ~Cancellable()                 = default;
    virtual int cancel(const int) noexcept = 0;
};

// One member of the mock overrides cancel() in both bases.
struct InheritedWorkflow : WorkflowBase, Cancellable {
    virtual ~InheritedWorkflow()                         = default;
    virtual int finish(DeepAlias<aliases::IntPair> pair) = 0;
};

// The mock class inherits the constructor that takes a Key.
class Gateway : protected Cancellable {
    struct Key {};

  public:
    struct Target {
        int port;
    };

    Gateway(Key, int hops) : hops(hops) {}
    explicit Gateway(int hops) : hops(hops * 10) {}
    virtual ~Gateway()                           = default;
    virtual int route(const Target &target, int) = 0;
    friend int  cancel_all(Gateway &gateway) { return gateway.cancel(1); }

    static constexpr Key key{};
    int                  hops;
};

struct Journal {
    virtual ~Journal() = default;
    virtual int record(int entry) { return entry; }
};

// The mock overrides the method that Courier inherits privately.
class Courier : Journal {
  public:
    virtual int deliver(int parcel) { return record(parcel); }
};

// Both mock classes accept the arguments of the inherited constructor. Only
// the first one derives from its target.
struct Endpoint {
    explicit Endpoint(int retries = 3) : retries(retries) {}
    int retries;
};
struct RemoteEndpoint : Endpoint {
    using Endpoint::Endpoint;
    virtual ~RemoteEndpoint() = default;
    virtual int ping()        = 0;
};
struct LocalEndpoint : Endpoint {
    using Endpoint::Endpoint;
    int ping() { return retries; }
};

} // namespace fixture::third_party
