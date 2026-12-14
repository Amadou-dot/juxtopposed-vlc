// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif
#include <vlc_common.h>
#include <vlc_preparser.h>
#include <vlc_picture.h>
#include <vlc_block.h>
#include "queue_thumbnail_decoder.hpp"
#include <QTransform>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>

namespace {
QImage decodeAt(vlc_object_t* context, const QUrl& url, const std::atomic_bool& cancelled,
                double position, vlc_tick_t timeout)
{
    if (cancelled || !url.isLocalFile()) return {};
    const auto deadline = vlc_tick_now() + timeout;
    vlc_preparser_cfg config{};
    config.types = VLC_PREPARSER_TYPE_THUMBNAIL;
    config.max_thumbnailer_threads = 1;
    config.timeout = timeout;
    config.external_process = false;
    std::unique_ptr<vlc_preparser_t, decltype(&vlc_preparser_Delete)> preparser(
        vlc_preparser_New(context, &config), vlc_preparser_Delete);
    if (!preparser) return {};
    std::unique_ptr<input_item_t, decltype(&input_item_Release)> item(
        input_item_New(url.toEncoded().constData(), nullptr), input_item_Release);
    if (!item) return {};
    // A background frame must not use every CPU or open hardware outputs
    // while the user's main player is decoding another video.
    for (const char* option : {"avcodec-hw=none", "avcodec-threads=1", "dav1d-thread-frames=1"})
        input_item_AddOption(item.get(), option, VLC_INPUT_OPTION_TRUSTED);
    struct Result {
        Result(vlc_object_t* context, const std::atomic_bool& cancelled)
            : context(context), cancelled(cancelled) {}
        vlc_object_t* context;
        const std::atomic_bool& cancelled;
        std::mutex mutex;
        std::condition_variable changed;
        bool ended = false;
        QImage image;
    } result{context, cancelled};
    static const vlc_thumbnailer_cbs callbacks = {
        [](vlc_preparser_req*, int status, picture_t* picture, void* opaque) {
            auto& result = *static_cast<Result*>(opaque);
            QImage image;
            if (status == VLC_SUCCESS && picture && !result.cancelled) {
                msg_Dbg(result.context, "Queue thumbnail frame time: %" PRId64 " us", picture->date);
                const auto& source = picture->format;
                const double aspect = double(source.i_visible_width) / std::max(1u, source.i_visible_height)
                    * (source.i_sar_num && source.i_sar_den ? double(source.i_sar_num) / source.i_sar_den : 1.0);
                block_t* pixels = nullptr;
                video_format_t format{};
                // Export scales encoded pixels but does not apply their display
                // orientation. Swap the limits before export, then orient the
                // pixels so the final image still fits the queue's preview box.
                const int maxWidth = ORIENT_IS_SWAP(source.orientation) ? 180 : 320;
                const int maxHeight = ORIENT_IS_SWAP(source.orientation) ? 320 : 180;
                const bool wide = aspect >= double(maxWidth) / maxHeight;
                if (picture_Export(result.context, &pixels, &format, picture, VLC_CODEC_RGBA,
                                   wide ? maxWidth : 0, wide ? 0 : maxHeight, false) == VLC_SUCCESS) {
                    if (format.i_width > 0 && format.i_width <= unsigned(maxWidth) && format.i_height > 0
                        && format.i_height <= unsigned(maxHeight) && pixels->i_buffer >= size_t(format.i_width) * format.i_height * 4) {
                        image = QImage(pixels->p_buffer, format.i_width, format.i_height,
                                       format.i_width * 4, QImage::Format_RGBA8888).copy();
                        QTransform orientation;
                        switch (source.orientation) {
                        case ORIENT_TOP_LEFT: break;
                        case ORIENT_TOP_RIGHT: orientation = QTransform(-1, 0, 0, 1, 0, 0); break;
                        case ORIENT_BOTTOM_LEFT: orientation = QTransform(1, 0, 0, -1, 0, 0); break;
                        case ORIENT_BOTTOM_RIGHT: orientation = QTransform(-1, 0, 0, -1, 0, 0); break;
                        case ORIENT_LEFT_TOP: orientation = QTransform(0, 1, 1, 0, 0, 0); break;
                        case ORIENT_LEFT_BOTTOM: orientation = QTransform(0, -1, 1, 0, 0, 0); break;
                        case ORIENT_RIGHT_TOP: orientation = QTransform(0, 1, -1, 0, 0, 0); break;
                        case ORIENT_RIGHT_BOTTOM: orientation = QTransform(0, -1, -1, 0, 0, 0); break;
                        }
                        image = image.transformed(orientation);
                    }
                    block_Release(pixels);
                }
            }
            {
                std::lock_guard lock(result.mutex);
                result.image = std::move(image);
                result.ended = true;
            }
            result.changed.notify_one();
        }
    };
    vlc_thumbnailer_arg args{};
    args.seek.type = decltype(args.seek)::VLC_THUMBNAILER_SEEK_POS;
    args.seek.pos = position;
    args.seek.speed = decltype(args.seek)::VLC_THUMBNAILER_SEEK_FAST;
    std::unique_ptr<vlc_preparser_req, decltype(&vlc_preparser_req_Release)> request(
        vlc_preparser_req_NewThumbnail(preparser.get(), item.get(), &args, &callbacks, &result),
        vlc_preparser_req_Release);
    if (!request || vlc_preparser_Submit(preparser.get(), request.get()) != VLC_SUCCESS) return {};
    msg_Dbg(context, "Queue thumbnail decode started at %.0f%%", position * 100);
    std::unique_lock lock(result.mutex);
    while (!result.ended && !cancelled) {
        const auto remaining = deadline - vlc_tick_now();
        if (remaining <= 0) break;
        result.changed.wait_for(lock, std::chrono::microseconds(std::min(remaining, VLC_TICK_FROM_MS(25))));
    }
    const bool completed = result.ended;
    lock.unlock();
    // Input startup failures can exit without a callback. Do not wait for one
    // after cancellation or the deadline; deleting the preparser joins its
    // executor and any callbacks before this stack-owned context goes away.
    // Both cancellation and deletion can call back synchronously.
    if (!completed)
        vlc_preparser_Cancel(preparser.get(), request.get());
    preparser.reset();
    const auto image = completed && !cancelled ? result.image : QImage{};
    msg_Dbg(context, "Queue thumbnail decode %s", cancelled ? "cancelled" : image.isNull() ? "unavailable" : "finished");
    return image;
}

bool nearlyBlack(const QImage& image)
{
    int brightPixels = 0;
    const int minimum = image.width() * image.height() / 100;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (qGray(image.pixel(x, y)) > 20 && ++brightPixels > minimum) return false;
    return true;
}
}

QueueThumbnailProvider::Decoder makeQueueThumbnailDecoder(vlc_object_t* context)
{
    return [context](const QUrl& url, const std::atomic_bool& cancelled) -> QImage {
        const auto deadline = vlc_tick_now() + VLC_TICK_FROM_SEC(15);
        QImage fallback;
        // Long-GOP files can seek to a fade even with precise seeking. Try a
        // couple of other positions, sharing the same time and decoder budget.
        for (const double position : {0.15, 0.35, 0.65}) {
            const auto remaining = deadline - vlc_tick_now();
            if (cancelled || remaining <= 0) break;
            auto image = decodeAt(context, url, cancelled, position, remaining);
            if (image.isNull()) break;
            if (!nearlyBlack(image)) return image;
            if (fallback.isNull()) fallback = std::move(image);
        }
        return cancelled ? QImage{} : fallback;
    };
}
