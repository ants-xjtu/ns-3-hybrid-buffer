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

#include "credit-scheduler.h"
#include "traffic-manager-config.h"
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

#include <array>
#include <cstdint>
#include <optional>
#include <set>
#include <sys/stat.h>
#include <unordered_map>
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
    struct Stats
    {
        uint64_t nTotalArrivedPackets;
        uint64_t nTotalArrivedBytes;

        uint64_t nTotalBufferedPackets; 
        uint64_t nTotalBufferedBytes;
        
        uint64_t nTotalSramBufferedPackets;
        uint64_t nTotalSramBufferedBytes;

        uint64_t nTotalDramBufferedPackets;
        uint64_t nTotalDramBufferedBytes;

        uint64_t nTotalDroppedPackets;
        uint64_t nTotalDroppedBytes;

        uint64_t nTotalSramDroppedPackets;
        uint64_t nTotalSramDroppedBytes;

        uint64_t nTotalDramDroppedPackets;
        uint64_t nTotalDramDroppedBytes;

        uint64_t nTotalAqmDroppedPackets;
        uint64_t nTotalAqmDroppedBytes;

        Stats();
    };

    static TypeId GetTypeId();

    TrafficManager();
    ~TrafficManager();

    const Stats& GetStats();

    void SetConfig(TrafficManagerConfig config);
    const TrafficManagerConfig& GetConfig();

    void SetNPort(uint32_t nPort);
    uint32_t GetNPort() const;

    void SetNTrafficClass(uint32_t nTrafficClass);
    uint32_t GetNTrafficClass() const;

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

    void AddCreditScheduler(Ptr<ScheduleNode> node);
    Ptr<ScheduleNode> GetCreditScheduler(uint32_t port) const;

    void SetEvictScheduler(Ptr<ScheduleNode> node);
    Ptr<ScheduleNode> GetEvictScheduler() const;

    void SetPriorityDTDropAlpha(uint32_t prio, double alpha);
    double GetPriorityDTDropAlpha(uint32_t prio) const;

    void SetPriorityDTEvictAlpha(uint32_t prio, double alpha);
    double GetPriorityDTEvictAlpha(uint32_t prio) const;

    uint32_t GetOnChipBufferSize() const;
    uint32_t GetNFreeOnChipBuffer() const;
    uint32_t GetNAllocatedOnChipBuffer() const;
    uint32_t GetNTotalOnChipBuffer() const;

    uint32_t GetOffChipBufferSize() const;
    uint32_t GetNFreeOffChipBuffer() const;
    uint32_t GetNAllocatedOffChipBuffer() const;
    uint32_t GetNTotalOffChipBuffer() const;

    uint32_t GetWcacheChunckSize() const;
    uint32_t GetNTotalWcacheChunck() const;
    uint32_t GetNFreeWcacheCunck() const;
    uint32_t GetNAllocatedWcacheChunck() const;

    uint64_t GetNTotalBufferedPackets() const;
    uint64_t GetNTotalBufferedBytes() const;
    uint64_t GetNTotalSramBufferedPackets() const;
    uint64_t GetNTotalSramBufferedBytes() const;
    uint64_t GetNTotalDramBufferedPackets() const;
    uint64_t GetNTotalDramBufferedBytes() const;
    uint64_t GetNTotalDroppedPackets() const;
    uint64_t GetNTotalDroppedBytes() const;
    uint64_t GetNTotalSramDroppedPackets() const;
    uint64_t GetNTotalSramDroppedBytes() const;
    uint64_t GetNTotalDramDroppedPackets() const;
    uint64_t GetNTotalDramDroppedBytes() const;
    uint64_t GetNTotalAqmDroppedPackets() const;
    uint64_t GetNTotalAqmDroppedBytes() const;
    uint64_t GetThemisHbmMinRank() const;
    uint64_t GetThemisHbmMinRank(uint32_t port) const;
    Ptr<DramBundle> GetThemisOpenDramBundle() const;
    Ptr<DramBundle> GetThemisOpenDramBundle(uint32_t port) const;
    bool ShouldStartThemisSwapOut() const;
    bool ShouldStartThemisSwapOut(uint32_t port) const;
    bool ShouldStartThemisSwapIn() const;
    bool ShouldStartThemisSwapIn(uint32_t port) const;
    bool ShouldStartThemisMigration() const;

    void CheckAdmission(Ptr<QueueDiscItem> item);

    uint32_t MapVOQId(uint32_t port, uint32_t tc) const;
    uint32_t MapVOQPort(uint32_t id);
    uint32_t MapVOQTC(uint32_t id);

    static const inline uint32_t MAX_PORT_NUM = 512; // max 512 ports
    static const inline uint32_t MAX_TC_NUM = 8; // 8 priorities per port
    static const inline uint32_t DEFAULT_PRIORITY = 2;
    static const inline TrafficManagerConfig::BufferManagerPolicy DEFAULT_BM_POLICY 
      = TrafficManagerConfig::BufferManagerPolicy::DT;

    using DTAlphaPriorityGroup = std::array<double, MAX_TC_NUM>;
  protected:
    void DoDispose() override;
    void DoInitialize() override;
  private:
    enum class ThemisReadReason
    {
        HEAD_DEQUEUE_READBACK,
        LOW_WATERMARK_SWAP_IN,
    };

    struct ThemisReadbackContext
    {
        ThemisReadReason reason;
        std::set<uint32_t> waitingPorts;
        std::set<Ptr<QueueDiscItem>> protectedHeadItems;
    };

    struct ThemisPortBlockState
    {
        bool blocked = false;
        uint32_t bundleId = 0;
    };

    struct ThemisOverflowSelection
    {
        std::vector<Ptr<QueueDiscItem>> residentVictims;
        std::vector<Ptr<QueueDiscItem>> incomingDrops;
    };

    struct ThemisSramRankComp
    {
        bool operator()(const Ptr<QueueDiscItem>& a, const Ptr<QueueDiscItem>& b) const;
    };

    struct ThemisHbmRankComp
    {
        bool operator()(const Ptr<DramBundle>& a, const Ptr<DramBundle>& b) const;
    };

    using ThemisSramIndex = std::multiset<Ptr<QueueDiscItem>, ThemisSramRankComp>;
    using ThemisHbmIndex = std::multiset<Ptr<DramBundle>, ThemisHbmRankComp>;

    struct ThemisPortwiseState
    {
        ThemisSramIndex sramIndex;
        ThemisHbmIndex hbmIndex;
        Ptr<DramBundle> openBundle;
    };

    void PacketAdmissionChecked(Ptr<QueueDiscItem> item, AdmissionControl::AdmissionDecision decision);
    void PacketDropped(Ptr<QueueDiscItem> item, AdmissionControl::DropClass dropClass);
    void PacketEnqueued(Ptr<QueueDiscItem> item);
    void PacketDequeued(std::vector<Ptr<QueueDiscItem>> &items);
    void PacketEvicted(std::vector<Ptr<QueueDiscItem>>& items,
                       std::optional<uint64_t> bundleRank = std::nullopt);
    
    void CreditReceived(uint32_t portId, uint32_t& credit);
    
    void ReadComplete(Ptr<QueueDiscItem> item);
    
    void CheckEviction();
    void DoEvict();
    bool DoRankBasedPushout();
    void StartThemisSwapOut();
    void StartThemisSwapOut(uint32_t port);
    void StartThemisSwapIn();
    void StartThemisSwapIn(uint32_t port);
    ThemisOverflowSelection SelectThemisOverflowVictims(
        const std::vector<Ptr<QueueDiscItem>>& incoming,
        const std::set<Ptr<QueueDiscItem>>& protectedIncoming = {}) const;
    void DropThemisBufferedSramItem(Ptr<QueueDiscItem> item);
    void DropThemisBufferedDramItem(Ptr<QueueDiscItem> item,
                                    Ptr<DramBundle> bundle,
                                    bool removeDramBuffer);
    void InsertThemisSramItem(Ptr<QueueDiscItem> item);
    bool RemoveThemisSramItem(Ptr<QueueDiscItem> item);
    void InsertThemisHbmBundle(Ptr<DramBundle> bundle, uint32_t port);
    bool RemoveThemisHbmBundle(Ptr<DramBundle> bundle);
    Ptr<DramBundle> SealThemisOpenDramBundle();
    Ptr<DramBundle> SealThemisOpenDramBundle(uint32_t port);
    void SetThemisOpenDramBundle(Ptr<DramBundle> bundle);
    void SetThemisOpenDramBundle(uint32_t port, Ptr<DramBundle> bundle);
    bool IsThemisPortwise() const;
    uint64_t GetThemisPortSramBufferOccupy(uint32_t port) const;
    uint32_t GetThemisBundlePort(Ptr<DramBundle> bundle) const;
    bool RequestThemisHeadBundleRead(Ptr<QueueDiscItem> head);
    bool StartThemisBundleReadback(Ptr<DramBundle> bundle,
                                   ThemisReadReason reason,
                                   const std::set<uint32_t>& waitingPorts);
    void OnThemisBundleReadComplete(Ptr<DramBundle> bundle,
                                    std::vector<Ptr<QueueDiscItem>> items);
    uint32_t GetThemisBundleSramBufferOccupy(Ptr<DramBundle> bundle) const;
    bool IsThemisPortBlocked(uint32_t port) const;
    void BlockThemisPort(uint32_t port, uint32_t bundleId);
    void UnblockThemisPort(uint32_t port, uint32_t bundleId);

    void EgressBufferUsage(uint32_t port);

    uint32_t m_nPort; // Number of router ports
    uint32_t m_nTrafficClass; // Number of traffic class

    Ptr<OffChipBuffer> m_offChipBuffer;
    std::vector<Ptr<OutputQueueManager>> m_oqManager;
    Ptr<OnChipBuffer> m_onChipBuffer;
    Ptr<AdmissionControl> m_admissionControl;
    Ptr<EvictionControl> m_evictionControl;
    Ptr<VirtualOutputQueueManager> m_voqManager;

    Stats m_stats;

    TrafficManagerConfig m_config;

    std::vector<Ptr<ScheduleNode>> m_creditScheduler;
    Ptr<ScheduleNode> m_evictScheduler;

    DTAlphaPriorityGroup m_dropAlphaPerPriority;
    DTAlphaPriorityGroup m_evictAlphaPerPriority;

    ThemisSramIndex m_themisSramIndex;
    ThemisHbmIndex m_themisHbmIndex;
    Ptr<DramBundle> m_themisOpenDramBundle;
    std::vector<ThemisPortwiseState> m_themisPortwiseStates;
    uint32_t m_themisPortwiseNextPort{0};
    std::unordered_map<uint32_t, ThemisReadbackContext> m_themisReadbackBundles;
    std::set<Ptr<QueueDiscItem>> m_themisPendingHeadItems;
    std::vector<ThemisPortBlockState> m_themisPortBlocks;

    // trace global status
    TracedCallback<Ptr<const QueueDiscItem>, AdmissionControl::AdmissionCheckResult, Ptr<const Node>> m_tracePacketArrival;
    TracedCallback<Ptr<const Node>> m_tracePacketDropped;
    TracedCallback<Ptr<const Node>> m_tracePacketEnqueued;
    TracedCallback<Ptr<const Node>> m_tracePacketDequeued;
    TracedCallback<Ptr<const Node>> m_tracePacketEvicted;
    // trace port status
    TracedCallback<Ptr<const QueueDiscItem>, Ptr<const Node>> m_tracePacketReadLatency;
    // trace egress port
    TracedCallback<uint32_t, Ptr<const Node>> m_traceEgressBufferUsage;
};

} // namespace ns3

#endif /* TRAFFIC_MANAGER_H */
