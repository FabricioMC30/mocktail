#include "runtime/webview_frame_bridge.h"

#include <map>
#include <mutex>
#include <utility>
#include <vector>

namespace mocktail::runtime {
namespace {

constexpr std::uint32_t kFrameDroppedAsSuperseded = 1;
using FrameKey = std::pair<std::uint64_t, std::uint64_t>;

struct InFlightFrame final {
  std::shared_ptr<WebViewHelperProcess> process;
  WebViewFrameMessage message;
  bool rendered = false;
};

class WebViewFrameBridge final {
 public:
  void SetProcess(std::shared_ptr<WebViewHelperProcess> process) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (process_ == process) {
      return;
    }
    DropQueuedFramesLocked();
    process_ = std::move(process);
    visible_ = false;
  }

  void SetVisible(bool visible) {
    std::lock_guard<std::mutex> lock(mutex_);
    visible_ = visible && process_ != nullptr && process_->running();
    if (!visible_) {
      DropQueuedFramesLocked();
    }
  }

  bool visible() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return visible_ && process_ != nullptr && process_->running();
  }

  bool Acquire(WebViewDmaBufFrame* output) {
    if (output == nullptr) {
      return false;
    }
    *output = {};
    std::lock_guard<std::mutex> lock(mutex_);
    if (!visible_ || process_ == nullptr || !process_->running()) {
      return false;
    }

    std::vector<WebViewFrameMessage> received;
    if (!process_->DrainFrames(&received)) {
      if (!process_->running()) {
        visible_ = false;
        process_.reset();
      }
      return false;
    }
    for (auto& message : received) {
      if (message.type == WebViewFrameMessageType::kFrameReady) {
        queued_.push_back(std::move(message));
      }
    }

    // Keep the freshest pending frame. Superseded buffers were never sampled
    // by GLES, so FRAME_ERROR safely completes their WPE ownership lifecycle.
    while (queued_.size() > 1) {
      WebViewFrameMessage stale = std::move(queued_.front());
      queued_.pop_front();
      process_->SendFrameError(stale.frame.frame_id,
                               stale.frame.surface_generation,
                               kFrameDroppedAsSuperseded);
    }
    if (queued_.empty()) {
      return false;
    }

    WebViewFrameMessage message = std::move(queued_.front());
    queued_.pop_front();
    const FrameKey key{message.frame.frame_id,
                       message.frame.surface_generation};
    if (in_flight_.find(key) != in_flight_.end() ||
        message.plane_fds.size() != message.frame.plane_count) {
      process_->SendFrameError(key.first, key.second,
                               kFrameDroppedAsSuperseded);
      return false;
    }

    output->frame_id = message.frame.frame_id;
    output->surface_generation = message.frame.surface_generation;
    output->width = message.frame.width;
    output->height = message.frame.height;
    output->pixel_format = message.frame.pixel_format;
    output->modifier = message.frame.modifier;
    output->plane_count = message.frame.plane_count;
    for (std::uint32_t i = 0; i < message.frame.plane_count; ++i) {
      output->planes[i] = message.frame.planes[i];
      output->plane_fds[i] = message.plane_fds[i];
    }
    output->rendering_fence_fd =
        message.has_rendering_fence ? message.rendering_fence_fd : -1;

    InFlightFrame entry;
    entry.process = process_;
    entry.message = std::move(message);
    in_flight_.emplace(key, std::move(entry));
    return true;
  }

  bool Rendered(std::uint64_t frame_id, std::uint64_t generation) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = in_flight_.find({frame_id, generation});
    if (it == in_flight_.end()) {
      return false;
    }
    if (it->second.rendered) {
      return true;
    }
    if (!it->second.process->SendFrameRendered(frame_id, generation)) {
      return false;
    }
    it->second.rendered = true;
    return true;
  }

  bool Released(std::uint64_t frame_id, std::uint64_t generation) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = in_flight_.find({frame_id, generation});
    if (it == in_flight_.end()) {
      return false;
    }
    const bool sent = it->second.process->SendFrameReleased(frame_id, generation);
    in_flight_.erase(it);
    return sent;
  }

  bool Error(std::uint64_t frame_id, std::uint64_t generation,
             std::uint32_t error_code) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = in_flight_.find({frame_id, generation});
    if (it == in_flight_.end()) {
      return false;
    }
    const bool sent =
        it->second.process->SendFrameError(frame_id, generation, error_code);
    in_flight_.erase(it);
    return sent;
  }

 private:
  void DropQueuedFramesLocked() {
    if (process_ != nullptr) {
      while (!queued_.empty()) {
        WebViewFrameMessage stale = std::move(queued_.front());
        queued_.pop_front();
        process_->SendFrameError(stale.frame.frame_id,
                                 stale.frame.surface_generation,
                                 kFrameDroppedAsSuperseded);
      }
    } else {
      queued_.clear();
    }
  }

  mutable std::mutex mutex_;
  std::shared_ptr<WebViewHelperProcess> process_;
  bool visible_ = false;
  std::deque<WebViewFrameMessage> queued_;
  std::map<FrameKey, InFlightFrame> in_flight_;
};

WebViewFrameBridge g_web_view_frame_bridge;

}  // namespace

void SetWebViewFrameBridgeProcess(
    std::shared_ptr<WebViewHelperProcess> process) {
  g_web_view_frame_bridge.SetProcess(std::move(process));
}

void SetWebViewFrameBridgeVisible(bool visible) {
  g_web_view_frame_bridge.SetVisible(visible);
}

}  // namespace mocktail::runtime

extern "C" bool mocktail_webview_frame_visible() {
  return mocktail::runtime::g_web_view_frame_bridge.visible();
}

extern "C" bool mocktail_webview_frame_acquire(
    mocktail::runtime::WebViewDmaBufFrame* frame) {
  return mocktail::runtime::g_web_view_frame_bridge.Acquire(frame);
}

extern "C" bool mocktail_webview_frame_rendered(std::uint64_t frame_id,
                                                std::uint64_t generation) {
  return mocktail::runtime::g_web_view_frame_bridge.Rendered(frame_id,
                                                              generation);
}

extern "C" bool mocktail_webview_frame_released(std::uint64_t frame_id,
                                                std::uint64_t generation) {
  return mocktail::runtime::g_web_view_frame_bridge.Released(frame_id,
                                                              generation);
}

extern "C" bool mocktail_webview_frame_error(std::uint64_t frame_id,
                                             std::uint64_t generation,
                                             std::uint32_t error_code) {
  return mocktail::runtime::g_web_view_frame_bridge.Error(frame_id, generation,
                                                           error_code);
}
