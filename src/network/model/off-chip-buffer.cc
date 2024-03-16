/*
 * Copyright (c) 2022 Xi'an Jiaotong University
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation;
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 * Authors: Shunlei Yang <yxlzqmysl0405@stu.xjtu.edu.cn>
 */

#include "off-chip-buffer.h"

#include "switch-mmu.h"

#include "ns3/double.h"
#include "ns3/enum.h"
#include "ns3/log.h"
#include "ns3/point-to-point-reorder-net-device.h"
#include "ns3/simulator.h"
#include "ns3/trace-source-accessor.h"
#include "ns3/uinteger.h"


#include <algorithm>

//using namespace Ramulator;

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("OffChipBuffer");

NS_OBJECT_ENSURE_REGISTERED(OffChipBuffer);

OffChipBuffer::Stats::Stats()
    : nTotalDramStoredPackets(0),
      nTotalWcacheStoredPackets(0)
{
}

TypeId
OffChipBuffer::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::OffChipBuffer")
            .SetParent<Object>()
            .SetGroupName("Network")
            .AddConstructor<OffChipBuffer>()
            .AddAttribute(
                "WcacheSize",
                "The Write-in Cache Buffer Size",
                // I don't why, but without static_cast, there will be linking error
                UintegerValue(static_cast<uint64_t>(DEFAULT_WCACHE_SIZE)),
                MakeUintegerAccessor(&OffChipBuffer::SetWcacheSize, &OffChipBuffer::GetWcacheSize),
                MakeUintegerChecker<uint64_t>())
            //
            // Trace Source
            //
            .AddTraceSource("DramReadStart",
                            "A packet is to be read from the DRAM",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramReadStart),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("DramWriteStart",
                            "A packet is to be written into the DRAM",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramWriteStart),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("DramReadComplete",
                            "A packet has been read from the DRAM",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramReadComplete),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("DramWriteComplete",
                            "A packet has been written into the DRAM",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceDramWriteComplete),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("WCacheReadComplete",
                            "A part of Packet has been read from the DRAM",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceWcacheReadComplete),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("WCacheWriteComplete",
                            "A part of Packet has been written from the DRAM",
                            MakeTraceSourceAccessor(&OffChipBuffer::m_traceWcacheWriteComplete),
                            "ns3::Packet::TracedCallback")                            

        ;

    return tid;
}

OffChipBuffer::OffChipBuffer()
    : m_wcacheUsed(0),
      m_stats()
{
    NS_LOG_FUNCTION(this);
}

OffChipBuffer::~OffChipBuffer()
{
    NS_LOG_FUNCTION(this);
}

const OffChipBuffer::Stats&
OffChipBuffer::GetStats()
{
    NS_LOG_FUNCTION(this);
    return m_stats;
}

bool
OffChipBuffer::SetMmu(Ptr<SwitchMmu> mmu)
{
    NS_LOG_FUNCTION(this << mmu);

    if (mmu == nullptr)
    {
        return false;
    }
    m_mmu = mmu;
    // Get node by object aggregation
    m_node = m_mmu->GetObject<Node>();
    return true;
}

Ptr<SwitchMmu>
OffChipBuffer::GetMmu() const
{
    NS_LOG_FUNCTION(this);
    return m_mmu;
}

bool
OffChipBuffer::SetWcacheSize(uint32_t size)
{
    NS_LOG_FUNCTION(this << size);
    m_wcacheSize = size;

    return true;
}

uint32_t
OffChipBuffer::GetWcacheSize() const
{
    NS_LOG_FUNCTION(this);
    return m_wcacheSize;
}

void
OffChipBuffer::SetDramSize(uint64_t size)
{
    NS_LOG_FUNCTION(this << size);

    m_bufferPool->SetDramSize(size);
}

uint64_t
OffChipBuffer::GetDramSize() const
{
    NS_LOG_FUNCTION(this);

    return m_bufferPool->GetDramSize();
}


void
OffChipBuffer::WritetoWcache(Ptr<Packet> packet) {
  NS_LOG_FUNCTION(this << packet);
  NS_LOG_DEBUG("Write Request Send Begin!");
  NS_LOG_DEBUG("The HBM Packet of Write Req is (" << packet->GetUid() << ")");

  uint32_t psize = packet->GetSize() + SwitchMmu::IPV4_INPUT_PKTSIZE_CORRECTION;

  // Check if wcache is still enough for the packet;
  NS_LOG_DEBUG("\tWcache Size:: " << m_wcacheSize << " usedWcacheSize:: " << m_wcacheUsed << " psize: " << psize);
  // WCache-Overflow ASSERT.
  NS_ASSERT_MSG((m_wcacheSize - m_wcacheUsed) > psize,
                "The Packet Size should be smaller"
                "than the Remained wcache Size!");

  // Write in the wcache First.
  // First, Modify some Wcache counters.
  uint32_t opsize = m_bufferPool->GetDramOpsize();
  m_wcacheUsed += ((psize / opsize + ((psize % opsize == 0) ? 0 : 1)) * opsize);

  // Second, add the Address Map.
  // set the Map to be 1 to represent the Packet is in wcache.
  packet->SetLocation(Packet::WCACHE);
}

bool
OffChipBuffer::Write(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this << packet);

    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    Packet::Location location = packet->GetLocation();

    // If already in the OFFCHIP or Wcache, Write should return error.
    if (location == Packet::WRITINGTOOFFCHIPBUFFER ||
        location == Packet::OFFCHIPBUFFER ||
        location == Packet::WCACHE)
    {
        return false;
    }

    NS_LOG_DEBUG("OffChipBuffer: Write.");
    NS_LOG_DEBUG("Write Start Time: " << Simulator::Now().As(Time::S));
    NS_LOG_DEBUG("The Write Packet Uid: (" << packet->GetUid() << ")");
    NS_LOG_DEBUG("\tThe input Packet's output port: " << port << " Queue Index: " << qIndex
                                                      << " Packet Priority: " << priority);

    WritetoWcache(packet);

    m_bufferPool->Write(packet);

    return true;
}

bool
OffChipBuffer::Read(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this << packet);
    uint32_t port = packet->GetMmuUsedPort();
    uint32_t qIndex = packet->GetMmuUsedQueueId();
    uint32_t priority = packet->GetMmuUsedPriority();
    Packet::Location location = packet->GetLocation();

    // Not in OffChipBuffer.
    if (location != Packet::WRITINGTOOFFCHIPBUFFER &&
        location != Packet::OFFCHIPBUFFER &&
        location != Packet::WCACHE)
    {
        NS_LOG_ERROR("Could not read the packet which is not in OFFCHIPBUFFER!\n");
        return false;
    }

    NS_LOG_DEBUG("OffChipBuffer: Read!");
    NS_LOG_DEBUG("Read Start Time: " << Simulator::Now().As(Time::S));
    NS_LOG_DEBUG("The Read Packet Uid: (" << packet->GetUid() << ")");
    NS_LOG_DEBUG("\tThe input Packet's Output port: " << port << " Queue Index: " << qIndex
                                                      << " Packet Priority: " << priority);

    m_bufferPool->Read(packet);

    return true;
}

uint64_t
OffChipBuffer::GetWcacheUsed() const
{
    NS_LOG_FUNCTION(this);
    return m_wcacheUsed;
}

uint64_t
OffChipBuffer::GetDramRemain() const
{
    NS_LOG_FUNCTION(this);
    
    return m_bufferPool->GetDramRemain();
}

void
OffChipBuffer::SubtractWcacheUsed(uint32_t size) {
  NS_LOG_FUNCTION(this << size);

  m_wcacheUsed -= size;
}

void
OffChipBuffer::AttachBufferPool(Ptr<BufferPool> bufferPool) {
  NS_LOG_FUNCTION(this << bufferPool);
    
  NS_ASSERT(bufferPool != nullptr);
    
  m_bufferPool = bufferPool;
}

void
OffChipBuffer::ReadComplete(Ptr<Packet> packet) {
  NS_LOG_FUNCTION(this << packet);
  
  // After Finished the Packet HBM Read Modify some counters
  m_mmu->FetchComplete(packet);
  
  // Add target netdevice enqueue to tell the netdevice that
  // Packet has been Read from Buffer. It is Time to send it.
  uint32_t port = packet->GetMmuUsedPort();
  Ptr<NetDevice> dev = m_node->GetDevice(port);

  m_mmu->HandleRequest(dev);
}

/*
  void
  SetDramSystem(Ramulator::IFrontend* frontend, Ramulator::IMemorySystem* memorysystem) {
    NS_LOG_FUNCTION(this << frontend);
    NS_LOG_FUNCTION(this << memorysystem);

    NS_ASSERT(frontend != nullptr);
    NS_ASSERT(memorysystem != nullptr);
    
    m_frontend = frontend;
    m_memorysystem = memorysystem;
  }
*/

} // namespace ns3
