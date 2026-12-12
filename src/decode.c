#include "decode.h"
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

struct Decoder {
    AVFormatContext *fmt;
    AVCodecContext *ctx;
    SwrContext *swr;
    AVPacket *pkt;
    AVFrame *frame;
    Sint32 *out;
    int out_cap, stream, rate, pending, draining;
    double skip_to;                                  /* used after seeking */
};

/* decode the next block into d->out; returns its length in frames */
static int decode_block(Decoder *d) {
    for (;;) {
        int r = avcodec_receive_frame(d->ctx, d->frame);
        if (r == 0) {
            if (d->frame->sample_rate != d->rate && d->swr) swr_free(&d->swr);
            if (!d->swr) {
                AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
                d->rate = d->frame->sample_rate;
                if (swr_alloc_set_opts2(&d->swr, &stereo, AV_SAMPLE_FMT_S32, d->rate, &d->frame->ch_layout,
                                        d->frame->format, d->rate, 0, NULL) < 0 || swr_init(d->swr) < 0)
                    return 0;
            }
            int want = swr_get_out_samples(d->swr, d->frame->nb_samples);
            if (want > d->out_cap) {
                d->out_cap = want;
                d->out = realloc(d->out, sizeof(Sint32) * 2 * (size_t)want);
                if (!d->out) exit(1);
            }
            uint8_t *dst = (uint8_t *)d->out;
            int n = swr_convert(d->swr, &dst, d->out_cap, (const uint8_t **)d->frame->extended_data,
                                d->frame->nb_samples);
            if (n <= 0) continue;
            if (d->skip_to > 0 && d->frame->best_effort_timestamp != AV_NOPTS_VALUE) {
                AVStream *s = d->fmt->streams[d->stream];
                int64_t start = s->start_time == AV_NOPTS_VALUE ? 0 : s->start_time;
                double t = (d->frame->best_effort_timestamp - start) * av_q2d(s->time_base);
                int drop = (int)((d->skip_to - t) * d->rate);
                if (drop >= n) continue;
                if (drop > 0) { n -= drop; memmove(d->out, d->out + 2 * drop, sizeof(Sint32) * 2 * (size_t)n); }
                d->skip_to = 0;
            }
            return n;
        }
        if (r != AVERROR(EAGAIN)) return 0;
        if (d->draining) return 0;
        r = av_read_frame(d->fmt, d->pkt);
        if (r < 0) { d->draining = 1; avcodec_send_packet(d->ctx, NULL); continue; }
        if (d->pkt->stream_index == d->stream) avcodec_send_packet(d->ctx, d->pkt);   /* bad packets are skipped */
        av_packet_unref(d->pkt);
    }
}

Decoder *dec_open(const char *path) {
    av_log_set_level(AV_LOG_QUIET);
    Decoder *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    char url[1100];
    snprintf(url, sizeof url, "file:%s", path);      /* so a ':' in a name is not a protocol */
    const AVCodec *codec = NULL;
    if (avformat_open_input(&d->fmt, url, NULL, NULL) < 0) goto fail;
    d->stream = av_find_best_stream(d->fmt, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
    if (d->stream < 0 || d->fmt->duration == AV_NOPTS_VALUE) {
        if (avformat_find_stream_info(d->fmt, NULL) < 0) goto fail;
        d->stream = av_find_best_stream(d->fmt, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
    }
    if (d->stream < 0 || !codec) goto fail;
    d->ctx = avcodec_alloc_context3(codec);
    if (!d->ctx || avcodec_parameters_to_context(d->ctx, d->fmt->streams[d->stream]->codecpar) < 0) goto fail;
    d->ctx->pkt_timebase = d->fmt->streams[d->stream]->time_base;
    if (avcodec_open2(d->ctx, codec, NULL) < 0) goto fail;
    d->pkt = av_packet_alloc();
    d->frame = av_frame_alloc();
    d->pending = decode_block(d);                    /* also tells us the real sample rate */
    if (d->pending <= 0) goto fail;
    return d;
fail:
    dec_close(d);
    return NULL;
}

int dec_read(Decoder *d, const Sint32 **samples) {
    int n = d->pending ? d->pending : decode_block(d);
    d->pending = 0;
    *samples = d->out;
    return n;
}

void dec_seek(Decoder *d, double seconds) {
    AVStream *s = d->fmt->streams[d->stream];
    int64_t start = s->start_time == AV_NOPTS_VALUE ? 0 : s->start_time;
    int64_t ts = start + (int64_t)(seconds / av_q2d(s->time_base));
    if (av_seek_frame(d->fmt, d->stream, ts, AVSEEK_FLAG_BACKWARD) < 0) return;
    avcodec_flush_buffers(d->ctx);
    d->pending = d->draining = 0;
    d->skip_to = seconds;
}

void dec_close(Decoder *d) {
    if (!d) return;
    swr_free(&d->swr);
    av_frame_free(&d->frame);
    av_packet_free(&d->pkt);
    avcodec_free_context(&d->ctx);
    avformat_close_input(&d->fmt);
    free(d->out);
    free(d);
}

int dec_rate(const Decoder *d) { return d->rate; }
int dec_seconds(const Decoder *d) {
    return d->fmt->duration == AV_NOPTS_VALUE ? 0 : (int)(d->fmt->duration / AV_TIME_BASE);
}
const char *dec_codec(const Decoder *d) {
    switch (d->ctx->codec_id) {
    case AV_CODEC_ID_FLAC: return "FLAC";
    case AV_CODEC_ID_MP3: return "MP3";
    case AV_CODEC_ID_AAC: return "AAC";
    case AV_CODEC_ID_ALAC: return "ALAC";
    default: return "Audio";
    }
}

const char *dec_tag(const Decoder *d, const char *name) {
    AVDictionaryEntry *e = av_dict_get(d->fmt->metadata, name, NULL, 0);
    return e && *e->value ? e->value : NULL;
}

const unsigned char *dec_picture(const Decoder *d, int *size) {
    for (unsigned i = 0; i < d->fmt->nb_streams; i++) {
        AVStream *s = d->fmt->streams[i];
        if (!(s->disposition & AV_DISPOSITION_ATTACHED_PIC)) continue;
        *size = s->attached_pic.size;
        return s->attached_pic.data;
    }
    return NULL;
}

float dec_gain(const Decoder *d, int album) {
    const char *g = dec_tag(d, album ? "REPLAYGAIN_ALBUM_GAIN" : "REPLAYGAIN_TRACK_GAIN");
    const char *p = dec_tag(d, album ? "REPLAYGAIN_ALBUM_PEAK" : "REPLAYGAIN_TRACK_PEAK");
    if (!g && album) { g = dec_tag(d, "REPLAYGAIN_TRACK_GAIN"); p = dec_tag(d, "REPLAYGAIN_TRACK_PEAK"); }
    if (!g) return 1.0f;
    float f = powf(10.0f, (float)atof(g) / 20.0f), peak = p ? (float)atof(p) : 0;
    if (peak > 0 && f * peak > 1.0f) f = 1.0f / peak;          /* never push into clipping */
    return f < 0 ? 1.0f : f > 4.0f ? 4.0f : f;
}
