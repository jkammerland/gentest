#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <iosfwd>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gentest::runner {

enum class AsyncLiveStatus {
    Suspended,
    Yielded,
    Running,
    Pass,
    Fail,
    Blocked,
    Skip,
    XFail,
    XPass,
};

struct AsyncLiveRowSnapshot {
    std::size_t              id = 0;
    std::string              name;
    AsyncLiveStatus          status = AsyncLiveStatus::Suspended;
    std::string              detail;
    std::string              suspend_file;
    std::string              suspend_label;
    std::string              suspend_uri;
    std::vector<std::string> recent_logs;
    std::size_t              log_count    = 0;
    unsigned                 suspend_line = 0;
    long long                duration_ms  = 0;
    bool                     final        = false;
};

using TerminalSizeQuery = std::pair<std::size_t, std::size_t> (*)();

struct AsyncTerminalSizeOverride {
    std::size_t       width  = 0;
    std::size_t       height = 0;
    TerminalSizeQuery query  = nullptr;
};

class AsyncStatusRenderer {
  public:
    using MonotonicClock = std::chrono::steady_clock;
    using MonotonicNow   = std::function<MonotonicClock::time_point()>;

    inline static constexpr auto kTerminalRefreshInterval = std::chrono::milliseconds{40};

    enum class Mode {
        Disabled,
        Virtual,
        Terminal,
    };

    enum class FinalRedraw {
        Now,
        WithResultLine, // The caller passes the returned line to result_line() next.
    };

    // Removes the rows while other code may write to the terminal directly.
    // The next redraw after the scope puts them below that output.
    class DirectOutputScope {
      public:
        explicit DirectOutputScope(AsyncStatusRenderer &renderer) : renderer_(renderer) { renderer_.set_rows_hidden(true); }
        ~DirectOutputScope() { renderer_.set_rows_hidden(false); }
        DirectOutputScope(const DirectOutputScope &)            = delete;
        DirectOutputScope &operator=(const DirectOutputScope &) = delete;

      private:
        AsyncStatusRenderer &renderer_;
    };

    AsyncStatusRenderer(std::ostream &out, Mode mode, bool color_output, AsyncTerminalSizeOverride size_override = {},
                        std::size_t log_tail_limit = 5, MonotonicNow monotonic_now = {});
    AsyncStatusRenderer(const AsyncStatusRenderer &)            = delete;
    AsyncStatusRenderer &operator=(const AsyncStatusRenderer &) = delete;
    ~AsyncStatusRenderer();

    [[nodiscard]] static auto terminal_mode(bool color_output) -> Mode;

    [[nodiscard]] auto enabled() const noexcept -> bool;
    void               add_case(std::size_t id, std::string_view name);
    void               mark_running(std::size_t id);
    void               mark_yielded(std::size_t id, std::string_view detail, std::string_view file = {},
                                    unsigned line = 0); // NOLINT(bugprone-easily-swappable-parameters)
    void               mark_suspended(std::size_t id, std::string_view detail, std::string_view file = {},
                                      unsigned line = 0); // NOLINT(bugprone-easily-swappable-parameters)
    auto               mark_final(std::size_t id, AsyncLiveStatus status, std::string_view detail, long long duration_ms,
                                  FinalRedraw redraw = FinalRedraw::Now) -> std::string;
    void               update_logs(std::size_t id, std::span<const std::string> recent_logs, std::size_t log_count);
    void               log(std::string_view message);
    void               result_line(std::string_view message);
    [[nodiscard]] auto next_refresh_deadline() const -> std::optional<MonotonicClock::time_point>;
    void               refresh_if_due();
    void               finish();

    [[nodiscard]] auto ordered_rows_for_test() const -> std::vector<AsyncLiveRowSnapshot>;
    [[nodiscard]] auto render_snapshot_for_test() const -> std::string;
    [[nodiscard]] auto completed_lines_for_test() const -> const std::vector<std::string> &;

  private:
    std::ostream                     *out_             = nullptr;
    Mode                              mode_            = Mode::Disabled;
    bool                              color_output_    = false;
    bool                              finished_        = false;
    std::size_t                       visible_lines_   = 0;
    std::size_t                       width_override_  = 0;
    std::size_t                       height_override_ = 0;
    TerminalSizeQuery                 terminal_size_;
    std::size_t                       log_tail_limit_ = 5;
    MonotonicNow                      monotonic_now_;
    MonotonicClock::time_point        last_terminal_refresh_{};
    bool                              has_terminal_refresh_     = false;
    bool                              terminal_refresh_pending_ = false;
    bool                              rows_hidden_              = false;
    mutable std::mutex                mtx_;
    std::vector<AsyncLiveRowSnapshot> rows_;
    std::vector<std::string>          completed_lines_;
    struct LocationParts {
        std::string label;
        std::string uri;
    };
    std::unordered_map<std::string, LocationParts> location_cache_;

    [[nodiscard]] auto output_width() const -> std::size_t;
    [[nodiscard]] auto terminal_rows() const -> std::size_t;
    [[nodiscard]] auto location_parts(std::string_view file, unsigned line) -> LocationParts;
    [[nodiscard]] auto ordered_rows_unlocked() const -> std::vector<AsyncLiveRowSnapshot>;
    [[nodiscard]] auto active_lines_for_render(bool hyperlink_locations) const -> std::vector<std::string>;
    void               set_rows_hidden(bool hidden);
    void               render(bool force_refresh = false);
    void               erase_terminal_block();
    void               draw_terminal_block(const std::vector<std::string> &lines);
    void               redraw_terminal(std::string_view message, bool has_message, bool sanitize_message);
    void               restore_terminal();
};

[[nodiscard]] auto async_live_status_text(AsyncLiveStatus status) -> std::string_view;
[[nodiscard]] auto async_live_status_color_name(AsyncLiveStatus status) -> std::string_view;

} // namespace gentest::runner
