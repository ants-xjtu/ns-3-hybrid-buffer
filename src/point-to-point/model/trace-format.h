#ifndef TRACE_FORMAT_H
#define TRACE_FORMAT_H
#include <cassert>
#include <cstdio>
#include <cstring>
#include <stddef.h>
#include <stdint.h>
#include <vector>

namespace ns3
{

enum PEvent
{
    Recv = 0,
    Enqu = 1,
    Dequ = 2,
    Drop = 3
};

struct TraceFormat
{
    uint64_t time;
    uint16_t node;
    uint8_t intf, qidx;
    uint32_t qlen;
    uint32_t sip, dip;
    uint16_t size;
    uint8_t l3Prot;
    uint8_t event;
    uint8_t ecn;      // this is the ip ECN bits
    uint8_t nodeType; // 0: host, 1: switch

    typedef struct
    {
        uint16_t sport, dport;
        uint32_t seq;
        uint64_t ts;
        uint16_t pg;
        // this does not include RdmaHeader's size, diff from udp's payload size.
        uint16_t payload;
    } DataFormat;

    typedef struct
    {
        uint16_t qfb;
        uint16_t total;
    } QfbTotalFormat;

    typedef struct
    {
        uint16_t sport, dport;
        uint16_t flags;
        uint16_t pg;
        uint32_t seq;
        uint64_t ts;
    } AckFormat;

    typedef struct
    {
        uint32_t time;
        uint32_t qlen;
        uint8_t qIndex;
    } PfcFormat;

    typedef struct
    {
        uint16_t sport, dport;
    } QpFormat;

    typedef struct
    {
        uint16_t fid;
        uint8_t qIndex;
        uint8_t ecnBits; // this is the ECN bits in the CNP

        union {
            QfbTotalFormat qfbtotal;
            uint32_t seq;
        };
    } CnpFormat;

    union {
        DataFormat data;
        CnpFormat cnp;
        AckFormat ack;
        PfcFormat pfc;
        QpFormat qp;
    };

    void Serialize(FILE* file)
    {
        fwrite(this, sizeof(TraceFormat), 1, file);
    }

    int Deserialize(FILE* file)
    {
        int ret = fread(this, sizeof(TraceFormat), 1, file);
        return ret;
    }
};

static inline const char*
EventToStr(enum PEvent e)
{
    switch (e)
    {
    case Recv:
        return "Recv";
    case Enqu:
        return "Enqu";
    case Dequ:
        return "Dequ";
    case Drop:
        return "Drop";
    default:
        return "????";
    }
}

} // namespace ns3
#endif
