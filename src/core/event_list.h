#ifndef DEH_CORE_EVENT_LIST_H
#define DEH_CORE_EVENT_LIST_H

#include "midi.h"

#include <clap/clap.h>

#include <array>
#include <cstdint>

namespace deh
{

// fixed capacity, time ordered clap_input_events; no allocation after construction
class InputEventList
{
  public:
    static constexpr uint32_t kCapacity = 1024;

    InputEventList();
    InputEventList(const InputEventList &) = delete;
    InputEventList &operator=(const InputEventList &) = delete;

    void clear() { count_ = 0; }
    bool push(const clap_event_header_t *ev);
    uint32_t size() const { return count_; }
    const clap_event_header_t *get(uint32_t i) const;
    const clap_input_events_t *clap() const { return &in_; }

  private:
    std::array<ClapEventStorage, kCapacity> events_;
    uint32_t count_{0};
    clap_input_events_t in_;
};

// hands every pushed event to a sink; the sink must be audio thread safe
class OutputEventList
{
  public:
    using Sink = bool (*)(void *ctx, const clap_event_header_t *ev);

    OutputEventList(Sink sink, void *ctx);
    OutputEventList(const OutputEventList &) = delete;
    OutputEventList &operator=(const OutputEventList &) = delete;

    const clap_output_events_t *clap() const { return &out_; }

  private:
    Sink sink_;
    void *ctx_;
    clap_output_events_t out_;
};

} // namespace deh

#endif // DEH_CORE_EVENT_LIST_H
