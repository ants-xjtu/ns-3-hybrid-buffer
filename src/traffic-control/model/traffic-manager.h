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

#ifndef TRAFFIC_MANAGER_H
#define TRAFFIC_MANAGER_H

#include "off-chip-buffer.h"
#include "output-queue-manager.h"
#include "on-chip-buffer.h"
#include "admission-control.h"
#include "eviction-control.h"
#include "virtual-output-queue-manager.h"

#include "ns3/net-device.h"
#include "ns3/nstime.h"
#include "ns3/node.h"
#include "ns3/ptr.h"
#include "ns3/traced-callback.h"
#include "ns3/traced-value.h"
#include "ns3/memory-system.h"

#include <cstdint>
#include <ostream>
#include <sys/stat.h>
#include <vector>

namespace ns3
{

class Packet;
class OffChipBuffer;

/**
 *
 * \ingroup network
 *
 * \brief  Traffic Management model used in switch/router
 *
 * Simple schematic of typical hybrid buffer switch mmu.
 *
 *          -----------------------------------------------------
 *          |                                  ______    ______  |
 *          |                               __|Wcache|__|      | |
 *          |   MMU    ------------------- /  |______|  |  D   | |
 *          |         |                  |/             |  R   | |
 *          |   ----> |Buffer Management |              |  A   | |
 *          |  packet |                  |\    ______   |  M   | |
 *          |          ------------------- \__| SRAM |  |(HBM) | |
 *          |                                 |______|  |______| |
 *          -----------------------------------------------------
 *
 * After packet get into MMU model of switch, there are a few
 * should be done before put it into Switch Buffer (SRAM or DRAM).
 *
 * First, we need to get all the traffic characteristics we need.
 *
 * Second, the Buffer Management will use all traffic characteris
 * -tics we get before, to determine whether the packet can be
 * accepted and where the packet should accepted(SRAM or DRAM).
 *
 * Third, load the packet into our Buffer. If the destination is
 * the DRAM, packet will be loaded into wcache first and then into
 * DRAM.
 *
 * This class holds together:
 *  - a memory model, which may have different type of memory
 *      together, like DRAM (HBM), SRAM, Cache.
 *  - a list of different set of Buffer Management algorithm,
 *    like DT, ABM, FB... to check if the Packet is legal to
 *    Ingress/Egress.
 *  - a list of counters which stand for the status of Memory.
 */
class TrafficManager : public Object
{
  public:
    enum class AdmissionPolicy
    {
      DT,
      BANDWIDTH_AWARE,
      NONE
    };

    enum class EvictionPolicy
    {
      DT,
      BANDWIDTH_AWARE,
      NONE
    };

    static std::string ToString(AdmissionPolicy policy);
    static std::string ToString(EvictionPolicy policy);

    struct RouterConfig
    {
        // used to configure attribute
        // mmu
        uint32_t nPort;
        uint32_t nPriority;
        // on chip buffer
        uint64_t sramBufferSize;
        uint64_t sramBufferNum;
        // off chip buffer
        uint64_t dramBufferSize;
        uint32_t dramBufferNum;
        uint32_t dramAtomicOpsize;
        uint32_t dramChannelNum;
        std::string dramConfigPath;
        // write buffer
        uint64_t writeBufferSize;
        uint64_t writeBufferNum;
        // prefetch buffer
        QueueSize prefetchBufferSize;
        // bm
        AdmissionPolicy admissionPolicy;
        EvictionPolicy evictionPolicy;
        // voq
        VirtualOutputQueueManager::QueueType queueType;

        using QID = std::pair<uint32_t, uint32_t>;
        std::map<QID, bool> m_protectedMap;

        RouterConfig();

        void Print(std::ostream& os) const;
    };

    struct Stats
    {
        uint64_t nTotalBufferedPackets; 
        uint64_t nTotalBufferedBytes;
        
        uint64_t nTotalSramBufferedPackets;
        uint64_t nTotalSramBufferedBytes;

        uint64_t nTotalDramBufferedPackets;
        uint64_t nTotalDramBufferedBytes;

        uint64_t nTotalDroppedPackets;
        uint64_t nTotalDroppedBytes;

        Stats();

        uint64_t GetNTotalBufferedPackets() const;

        uint64_t GetNTotalBufferedBytes() const;

        uint64_t GetNTotalSramBufferedPackets() const;

        uint64_t GetNTotalSramBufferedBytes() const;

        uint64_t GetNTotalDramBufferedPackets() const;

        uint64_t GetNTotalDramBufferedBytes() const;

        uint64_t GetNTotalDroppedPackets() const;

        uint64_t GetNTotalDroppedBytes() const;
    };

    static TypeId GetTypeId();

    TrafficManager();

    ~TrafficManager() override;

    const Stats& GetStats();

    void SetNPort(uint32_t nPort);

    uint32_t GetNPort() const;

    void SetNPriority(uint32_t nPriority);

    uint32_t GetNPriority() const;

    void SetOnChipBuffer(Ptr<OnChipBuffer> onChipBuffer);

    Ptr<OnChipBuffer> GetOnChipBuffer() const;

    void SetOffChipBuffer(Ptr<OffChipBuffer> offChipBuffer);

    Ptr<OffChipBuffer> GetOffChipBuffer() const;

    void SetAdmissionControl(Ptr<AdmissionControl> admissionControl);

    Ptr<AdmissionControl> GetAdmissionControl() const;

    void SetEvictionControl(Ptr<EvictionControl> evictionControl);

    Ptr<EvictionControl> GetEvictionControl() const;

    void SetVOQManager(Ptr<VirtualOutputQueueManager> voqManager);

    Ptr<VirtualOutputQueueManager> GetVOQManager() const;

    void SetOQManager(std::vector<Ptr<OutputQueueManager>> oqManager);

    void AddOQManager(Ptr<OutputQueueManager> oqManager);

    const std::vector<Ptr<OutputQueueManager>>& GetOQManager() const;

    Ptr<OutputQueueManager> GetOQManager(size_t index) const;

    uint64_t GetOnChipBufferSize() const;

    uint64_t GetNFreeOnChipBuffer() const;

    uint64_t GetOffChipBufferSize() const;

    uint64_t GetNFreeOffChipBuffer() const;

    uint64_t GetWriteBufferSize() const;

    uint64_t GetNFreeWriteBuffer() const;

    uint64_t GetNTotalBufferedPackets() const;

    uint64_t GetNTotalBufferedBytes() const;

    uint64_t GetNTotalSramBufferedPackets() const;

    uint64_t GetNTotalSramBufferedBytes() const;

    uint64_t GetNTotalDramBufferedPackets() const;

    uint64_t GetNTotalDramBufferedBytes() const;

    uint64_t GetNTotalDroppedPackets() const;

    uint64_t GetNTotalDroppedBytes() const;

    void CheckAdmission(Ptr<QueueDiscItem> item);
    
    static const inline uint32_t MAX_PORT_NUM = 512;
    static const inline uint32_t MAX_PRIORITY_NUM = 8;
    static const inline QueueSize DEFAULT_PREFETCH_BUFFER_SIZE = QueueSize("64KB"); // 64KB
    static const inline AdmissionPolicy DEFAULT_ADMISSION_POLICY = AdmissionPolicy::DT;
    static const inline EvictionPolicy DEFAULT_EVICTION_POLICY = EvictionPolicy::DT;
  protected:
    void DoDispose() override;
    void DoInitialize() override;
  private:
    void PacketAdmissionChecked(Ptr<QueueDiscItem> item, AdmissionControl::AdmissionCheckResult res);
    void PacketDropped(Ptr<QueueDiscItem> item);
    void PacketEnqueued(uint32_t port, Ptr<QueueDiscItem> item);
    void PacketDequeued(uint32_t port, std::vector<Ptr<QueueDiscItem>> &items);
    void PacketEvicted(std::vector<Ptr<QueueDiscItem>> &items);
    void CreditReceived(uint32_t portId, uint64_t credit);
    void EvictNextBatch();
    void PacketEnqueuedDram(std::vector<Ptr<QueueDiscItem>> &items);
    void ReadComplete(Ptr<QueueDiscItem> item);
    void PortSend(Ptr<const QueueDiscItem> item);
    void CheckEviction();

    uint32_t m_nPort; // Number of router ports
    uint32_t m_nPriority; // Number of priorities per port

    Ptr<OffChipBuffer> m_offChipBuffer;
    std::vector<Ptr<OutputQueueManager>> m_oqManager;
    Ptr<OnChipBuffer> m_onChipBuffer;
    Ptr<AdmissionControl> m_admissionControl;
    Ptr<EvictionControl> m_evictionControl;
    Ptr<VirtualOutputQueueManager> m_voqManager;

    Stats m_stats;

    // trace global status
    TracedCallback<Ptr<const QueueDiscItem>, Ptr<const Node>> m_tracePacketArrival;
    TracedCallback<Ptr<const Node>> m_tracePacketDropped;
    TracedCallback<Ptr<const Node>> m_tracePacketEnqueued;
    TracedCallback<Ptr<const Node>> m_tracePacketDequeued;
    TracedCallback<Ptr<const Node>> m_tracePacketEvicted;
    // trace port status
    TracedCallback<Ptr<const QueueDiscItem>, Ptr<const Node>> m_tracePortSend;
};

using FloatPriomap = std::array<double, TrafficManager::MAX_PRIORITY_NUM>;
using IntegerPriomap = std::array<uint64_t, TrafficManager::MAX_PRIORITY_NUM>;

std::ostream& operator<<(std::ostream& os, const FloatPriomap& priomap);
std::istream& operator>>(std::istream& is, FloatPriomap& priomap);

std::ostream& operator<<(std::ostream& os, const IntegerPriomap& priomap);
std::istream& operator>>(std::istream& is, IntegerPriomap& priomap);

ATTRIBUTE_HELPER_HEADER(FloatPriomap);
ATTRIBUTE_HELPER_HEADER(IntegerPriomap);

} // namespace ns3

#endif /* TRAFFIC_MANAGER_H */
