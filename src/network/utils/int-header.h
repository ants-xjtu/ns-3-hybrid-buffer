#ifndef INT_HEADER_H
#define INT_HEADER_H

#include "ns3/buffer.h"

#include <cstdio>
#include <stdint.h>

namespace ns3
{

class IntHop
{
  public:
    static const uint32_t timeWidth = 24;
    static const uint32_t bytesWidth = 20;
    static const uint32_t qlenWidth = 17;
    static const uint64_t lineRateValues[8];

    struct IntMetaData
    {
        uint64_t lineRate : 64 - timeWidth - bytesWidth - qlenWidth,
            time : timeWidth, bytes : bytesWidth, qlen : qlenWidth;
    };

    union {
        struct IntMetaData md;
        uint32_t buf[2];
    };

    static const uint32_t byteUnit = 128;
    static const uint32_t qlenUnit = 80;
    static uint32_t multi;

    uint64_t GetLineRate()
    {
        return lineRateValues[md.lineRate];
    }

    uint64_t GetBytes()
    {
        return (uint64_t)md.bytes * byteUnit * multi;
    }

    uint32_t GetQlen()
    {
        return (uint32_t)md.qlen * qlenUnit * multi;
    }

    uint64_t GetTime()
    {
        return md.time;
    }

    void Set(uint64_t _time, uint64_t _bytes, uint32_t _qlen, uint64_t _rate)
    {
        md.time = _time;
        md.bytes = _bytes / (byteUnit * multi);
        md.qlen = _qlen / (qlenUnit * multi);
        switch (_rate)
        {
        case 25000000000lu:
            md.lineRate = 0;
            break;
        case 50000000000lu:
            md.lineRate = 1;
            break;
        case 100000000000lu:
            md.lineRate = 2;
            break;
        case 200000000000lu:
            md.lineRate = 3;
            break;
        case 400000000000lu:
            md.lineRate = 4;
            break;
        case 0lu:
            md.lineRate = 5;
            break;
        case 100lu:
            md.lineRate = 6;
            break;
        case 40000000000lu:
            md.lineRate = 7;
            break;
        default:
            std::cout << "Error: IntHeader unknown rate: " << _rate << std::endl;
            break;
        }
    }

    uint64_t GetBytesDelta(IntHop& b)
    {
        if (md.bytes >= b.md.bytes)
            return (md.bytes - b.md.bytes) * byteUnit * multi;
        else
            return (md.bytes + (1 << bytesWidth) - b.md.bytes) * byteUnit * multi;
    }

    uint64_t GetTimeDelta(IntHop& b)
    {
        if (md.time >= b.md.time)
            return md.time - b.md.time;
        else
            return md.time + (1 << timeWidth) - b.md.time;
    }
};

class IntHeader
{
  public:
    static const uint32_t maxHop = 5;

    enum Mode
    {
        NORMAL = 0,
        TS = 1,
        PINT = 2,
        NONE
    };

    static Mode mode;
    static int pint_bytes;

    struct PowerLh
    {
        uint8_t power_lo8, power_hi8;
    };

    typedef struct
    {
        IntHop hop[maxHop];
        uint16_t nhop;
    } StackedHeader;

    union PowerHeader {
        uint16_t power;
        struct PowerLh powerlh;
    };

    // Note: the structure of IntHeader must have no internal padding, because we will directly
    // transform the part of packet buffer to IntHeader*
    union {
        StackedHeader sh;

        uint64_t ts;

        union PowerHeader pint;
    };

    IntHeader();
    static uint32_t GetStaticSize();
    void PushHop(uint64_t time, uint64_t bytes, uint32_t qlen, uint64_t rate);
    void Serialize(Buffer::Iterator start) const;
    uint32_t Deserialize(Buffer::Iterator start);
    uint64_t GetTs(void);
    uint16_t GetPower(void);
    void SetPower(uint16_t);
};

} // namespace ns3

#endif /* INT_HEADER_H */
