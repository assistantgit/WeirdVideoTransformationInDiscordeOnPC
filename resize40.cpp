#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

constexpr int TARGET_HEIGHT = 40;

static void print_av_error(const char* msg, int err) {
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(err, buf, sizeof(buf));
    std::cerr << msg << ": " << buf << "\n";
}

int main(int argc, char** argv) {
#ifdef _WIN32
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    std::vector<std::string> utf8_args;
    if (wargv) {
        for (int i = 0; i < wargc; ++i) {
            int len = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, nullptr, 0, nullptr, nullptr);
            std::string s(len > 0 ? len - 1 : 0, '\0');
            if (len > 0) WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, s.data(), len, nullptr, nullptr);
            utf8_args.push_back(std::move(s));
        }
        LocalFree(wargv);
    }
    if (utf8_args.size() < 3) {
        std::cerr << "Usage: " << (utf8_args.empty() ? "resize40" : utf8_args[0]) << " <input_video> <output_video>\n";
        return 1;
    }
    const char* in_path = utf8_args[1].c_str();
    const char* out_path = utf8_args[2].c_str();
#else
    if (argc < 3) {
        std::cerr << "Usage: " << argv[0] << " <input_video> <output_video>\n";
        return 1;
    }

    const char* in_path = argv[1];
    const char* out_path = argv[2];
#endif

    AVFormatContext* in_fmt = nullptr;
    if (int err = avformat_open_input(&in_fmt, in_path, nullptr, nullptr); err < 0) {
        print_av_error("Failed to open input", err);
        return 1;
    }

    if (int err = avformat_find_stream_info(in_fmt, nullptr); err < 0) {
        print_av_error("Failed to find stream info", err);
        avformat_close_input(&in_fmt);
        return 1;
    }

    int video_idx = av_find_best_stream(in_fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (video_idx < 0) {
        std::cerr << "No video stream found\n";
        avformat_close_input(&in_fmt);
        return 1;
    }

    AVStream* in_video = in_fmt->streams[video_idx];
    const AVCodec* dec = avcodec_find_decoder(in_video->codecpar->codec_id);
    if (!dec) {
        std::cerr << "Decoder not found\n";
        avformat_close_input(&in_fmt);
        return 1;
    }

    AVCodecContext* dec_ctx = avcodec_alloc_context3(dec);
    avcodec_parameters_to_context(dec_ctx, in_video->codecpar);
    if (int err = avcodec_open2(dec_ctx, dec, nullptr); err < 0) {
        print_av_error("Failed to open decoder", err);
        avcodec_free_context(&dec_ctx);
        avformat_close_input(&in_fmt);
        return 1;
    }

    // Preserve aspect ratio, force even width for yuv420p
    int out_w = (dec_ctx->width * TARGET_HEIGHT) / dec_ctx->height;
    if (out_w < 2) out_w = 2;
    if (out_w % 2 != 0) out_w += 1;
    int out_h = TARGET_HEIGHT;

    AVFormatContext* out_fmt = nullptr;
    if (int err = avformat_alloc_output_context2(&out_fmt, nullptr, nullptr, out_path); err < 0 || !out_fmt) {
        print_av_error("Failed to allocate output context", err);
        avcodec_free_context(&dec_ctx);
        avformat_close_input(&in_fmt);
        return 1;
    }

    const AVCodec* enc = avcodec_find_encoder(AV_CODEC_ID_H264);
    if (!enc) enc = avcodec_find_encoder(out_fmt->oformat->video_codec);
    if (!enc) {
        std::cerr << "No suitable video encoder found\n";
        avformat_free_context(out_fmt);
        avcodec_free_context(&dec_ctx);
        avformat_close_input(&in_fmt);
        return 1;
    }

    AVStream* out_video = avformat_new_stream(out_fmt, nullptr);
    AVCodecContext* enc_ctx = avcodec_alloc_context3(enc);
    enc_ctx->width = out_w;
    enc_ctx->height = out_h;
    enc_ctx->pix_fmt = AV_PIX_FMT_YUV420P;
    enc_ctx->time_base = in_video->time_base;
    enc_ctx->framerate = av_guess_frame_rate(in_fmt, in_video, nullptr);
    if (out_fmt->oformat->flags & AVFMT_GLOBALHEADER) {
        enc_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    }

    if (int err = avcodec_open2(enc_ctx, enc, nullptr); err < 0) {
        print_av_error("Failed to open encoder", err);
        avcodec_free_context(&enc_ctx);
        avformat_free_context(out_fmt);
        avcodec_free_context(&dec_ctx);
        avformat_close_input(&in_fmt);
        return 1;
    }

    avcodec_parameters_from_context(out_video->codecpar, enc_ctx);
    out_video->time_base = enc_ctx->time_base;

    if (!(out_fmt->oformat->flags & AVFMT_NOFILE)) {
        if (int err = avio_open(&out_fmt->pb, out_path, AVIO_FLAG_WRITE); err < 0) {
            print_av_error("Failed to open output file", err);
            avcodec_free_context(&enc_ctx);
            avformat_free_context(out_fmt);
            avcodec_free_context(&dec_ctx);
            avformat_close_input(&in_fmt);
            return 1;
        }
    }

    if (int err = avformat_write_header(out_fmt, nullptr); err < 0) {
        print_av_error("Failed to write header", err);
        avio_closep(&out_fmt->pb);
        avcodec_free_context(&enc_ctx);
        avformat_free_context(out_fmt);
        avcodec_free_context(&dec_ctx);
        avformat_close_input(&in_fmt);
        return 1;
    }

    SwsContext* sws = sws_getContext(
        dec_ctx->width, dec_ctx->height, dec_ctx->pix_fmt,
        out_w, out_h, enc_ctx->pix_fmt,
        SWS_BICUBIC, nullptr, nullptr, nullptr
    );

    AVPacket* pkt = av_packet_alloc();
    AVPacket* out_pkt = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    AVFrame* scaled = av_frame_alloc();
    scaled->format = enc_ctx->pix_fmt;
    scaled->width = out_w;
    scaled->height = out_h;
    av_frame_get_buffer(scaled, 0);

    auto encode_and_write = [&](AVFrame* f) {
        if (avcodec_send_frame(enc_ctx, f) < 0) return;
        while (avcodec_receive_packet(enc_ctx, out_pkt) == 0) {
            out_pkt->stream_index = out_video->index;
            av_packet_rescale_ts(out_pkt, enc_ctx->time_base, out_video->time_base);
            av_interleaved_write_frame(out_fmt, out_pkt);
            av_packet_unref(out_pkt);
        }
    };

    while (av_read_frame(in_fmt, pkt) >= 0) {
        if (pkt->stream_index == video_idx) {
            if (avcodec_send_packet(dec_ctx, pkt) == 0) {
                while (avcodec_receive_frame(dec_ctx, frame) == 0) {
                    av_frame_make_writable(scaled);
                    sws_scale(sws, frame->data, frame->linesize, 0, dec_ctx->height,
                              scaled->data, scaled->linesize);
                    scaled->pts = frame->pts;
                    encode_and_write(scaled);
                    av_frame_unref(frame);
                }
            }
        }
        av_packet_unref(pkt);
    }

    // Flush decoder and encoder
    avcodec_send_packet(dec_ctx, nullptr);
    while (avcodec_receive_frame(dec_ctx, frame) == 0) {
        av_frame_make_writable(scaled);
        sws_scale(sws, frame->data, frame->linesize, 0, dec_ctx->height,
                  scaled->data, scaled->linesize);
        scaled->pts = frame->pts;
        encode_and_write(scaled);
        av_frame_unref(frame);
    }
    encode_and_write(nullptr);

    av_write_trailer(out_fmt);

    sws_freeContext(sws);
    av_frame_free(&scaled);
    av_frame_free(&frame);
    av_packet_free(&out_pkt);
    av_packet_free(&pkt);
    if (!(out_fmt->oformat->flags & AVFMT_NOFILE)) avio_closep(&out_fmt->pb);
    avcodec_free_context(&enc_ctx);
    avformat_free_context(out_fmt);
    avcodec_free_context(&dec_ctx);
    avformat_close_input(&in_fmt);

    std::cout << "Done! Output size: " << out_w << "x" << out_h << "\n";
    return 0;
}
