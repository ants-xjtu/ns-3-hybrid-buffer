#include "bandwidth-aware-eviction-control.h"
#include "eviction-control.h"
#include "off-chip-buffer.h"
#include "on-chip-buffer.h"
#include "traffic-manager.h"
#include "virtual-output-queue-manager.h"

#include "ns3/uinteger.h"

#include <cstdint>
#include <vector>

namespace ns3
{
NS_LOG_COMPONENT_DEFINE("BandwidthAwareEvictionControl");

NS_OBJECT_ENSURE_REGISTERED(BandwidthAwareEvictionControl);

TypeId
BandwidthAwareEvictionControl::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::BandwidthAwareEvictionControl")
            .SetParent<EvictionControl>()
            .SetGroupName("TrafficControl")
            .AddConstructor<BandwidthAwareEvictionControl>()
            .AddAttribute(
                "PortNum",
                "Number of port",
                UintegerValue(TrafficManager::MAX_PORT_NUM),
                MakeUintegerAccessor(&BandwidthAwareEvictionControl::SetNPort, &BandwidthAwareEvictionControl::GetNPort),
                MakeUintegerChecker<uint32_t>(1, TrafficManager::MAX_PRIORITY_NUM))
            .AddAttribute(
                "PriorityNum",
                "Number of priority per port",
                UintegerValue(TrafficManager::MAX_PRIORITY_NUM),
                MakeUintegerAccessor(&BandwidthAwareEvictionControl::SetNPriority, &BandwidthAwareEvictionControl::GetNPriority),
                MakeUintegerChecker<uint32_t>(1, TrafficManager::MAX_PRIORITY_NUM))
            .AddAttribute(
                "WeightNum",
                "Number of weight queues",
                UintegerValue(BandwidthAwareEvictionControl::DEFAULT_WEIGHT_NUM),
                MakeUintegerAccessor(&BandwidthAwareEvictionControl::SetNWeight, &BandwidthAwareEvictionControl::GetNWeight),
                MakeUintegerChecker<uint32_t>(1, BandwidthAwareEvictionControl::DEFAULT_WEIGHT_NUM))
            .AddAttribute(
                "WeightUpdateTh",
                "Weight Update Threshold",
                UintegerValue(BandwidthAwareEvictionControl::DEFAULT_UPDATE_TH),
                MakeUintegerAccessor(&BandwidthAwareEvictionControl::m_weightUpdateThreshold),
                MakeUintegerChecker<uint64_t>())
            .AddAttribute(
                "EvictAlphaPriomap",
                "The DT eviction alpha for each priority",
                FloatPriomapValue(FloatPriomap{{4, 2,  1, 3.0 / 4, 3.0 / 8, 5.0 / 16, 9.0 / 32, 17.0 / 64}}),
                MakeFloatPriomapAccessor(&BandwidthAwareEvictionControl::m_evictAlphaPerPriority),
                MakeFloatPriomapChecker())
            .AddAttribute(
                "StopEvictThPriomap",
                "The stop evict threshold for each priority",
                IntegerPriomapValue(IntegerPriomap{{88L << 10, 80L << 10, 72L << 10, 64L << 10, 56L << 10, 48L << 10, 40L << 10, 32L << 10}}),
                MakeIntegerPriomapAccessor(&BandwidthAwareEvictionControl::m_stopEvictThPerPriority),
                MakeIntegerPriomapChecker());    
    ;
    return tid;
}

BandwidthAwareEvictionControl::BandwidthAwareEvictionControl()
    : m_maxRank(0),
    m_minRank(0)
{
    NS_LOG_FUNCTION(this);
}

BandwidthAwareEvictionControl::~BandwidthAwareEvictionControl()
{
    NS_LOG_FUNCTION(this);
}

void
BandwidthAwareEvictionControl::DoInitialize()
{
    NS_LOG_FUNCTION(this);
    
    m_LastRank.resize(m_nWeight, 0);
    m_quota.resize(m_nWeight);
    for (uint32_t weight = 0; weight < m_nWeight; weight++) {
        m_quota[weight] = m_nWeight - weight;
    }
    m_lastWeight = 0; // start from highest priority

    m_step.resize(m_nPort);
    for (uint32_t port = 0; port < m_nPort; port++) {
        m_step[port].resize(m_nPriority, 0);
    }
}

void
BandwidthAwareEvictionControl::SetNPort(uint32_t nPort)
{
    NS_LOG_FUNCTION(this);
    m_nPort = nPort;
}

uint32_t 
BandwidthAwareEvictionControl::GetNPort() const
{
    NS_LOG_FUNCTION(this);
    return m_nPort;
}

void 
BandwidthAwareEvictionControl::SetNPriority(uint32_t nPriority)
{
    NS_LOG_FUNCTION(this);
    m_nPriority = nPriority;
}

uint32_t 
BandwidthAwareEvictionControl::GetNPriority() const
{
    NS_LOG_FUNCTION(this);
    return m_nPriority;
}

void 
BandwidthAwareEvictionControl::SetNWeight(uint32_t nWeight)
{
    NS_LOG_FUNCTION(this);
    m_nWeight = nWeight;
}

uint32_t
BandwidthAwareEvictionControl::GetNWeight() const
{
    NS_LOG_FUNCTION(this);
    return m_nWeight;
}

void
BandwidthAwareEvictionControl::SetUpdateThreshold(uint64_t th)
{
    NS_LOG_FUNCTION(this);
    m_weightUpdateThreshold = th;
}

uint64_t
BandwidthAwareEvictionControl::GetUpdateThreshold() const
{
    NS_LOG_FUNCTION(this);
    return m_weightUpdateThreshold;
}

void
BandwidthAwareEvictionControl::SetPriorityDTEvictAlpha(uint32_t prio, double alpha)
{
    NS_LOG_FUNCTION(this << prio << alpha);
    m_evictAlphaPerPriority[prio] = alpha;
}

double
BandwidthAwareEvictionControl::GetPriorityDTEvictAlpha(uint32_t prio) const
{
    NS_LOG_FUNCTION(this << prio);
    return m_evictAlphaPerPriority[prio];
}

void
BandwidthAwareEvictionControl::SetPriorityStopEvictTh(uint32_t prio, uint64_t th)
{
    NS_LOG_FUNCTION(this << prio << th);
    m_stopEvictThPerPriority[prio] = th;
}

uint64_t
BandwidthAwareEvictionControl::GetPriorityStopEvictTh(uint32_t prio) const
{
    NS_LOG_FUNCTION(this << prio);
    return m_stopEvictThPerPriority[prio];
}

bool
BandwidthAwareEvictionControl::DoCheckEviction(std::vector<Ptr<QueueDiscItem>> &packetEvicted)
{
    NS_LOG_FUNCTION(this);
    Ptr<VirtualOutputQueueManager> voqManager = GetObject<VirtualOutputQueueManager>();
    Ptr<OffChipBuffer> offChipBuffer = GetObject<OffChipBuffer>();
    Ptr<DramRequestScheduler> scheduler = offChipBuffer->GetDramScheduler();
    Ptr<OnChipBuffer> onChipBuffer = GetObject<OnChipBuffer>();

    uint64_t sram_buffer_remain = onChipBuffer->GetNFreeOnChipBuffer();
    uint64_t write_buffer_remain = offChipBuffer->GetNFreeWriteBuffer();
    uint64_t write_buffer_allocated = offChipBuffer->GetNAllocatedWriteBuffer();
    uint64_t dram_buffer_remain = offChipBuffer->GetNFreeOffChipBuffer();
    uint64_t dram_buffer_size = offChipBuffer->GetOffChipBufferSize();
    uint64_t write_buffer_size = offChipBuffer->GetWriteBufferSize();
    uint64_t write_buffer_required = dram_buffer_size / write_buffer_size;

    // check congest voq
    for (uint32_t port = 0; port < m_nPort; port++) {
        for (uint32_t prio = 0; prio < m_nPriority; prio++) {
            uint64_t sram_buffer_occupy = voqManager->GetNSramBufferOccupy(port, prio);
            uint64_t totalByte = voqManager->GetNTotalBytes(port, prio);
            double alpha = GetPriorityDTEvictAlpha(prio);
            uint64_t stopEvictTh = GetPriorityStopEvictTh(prio);
            VirtualOutputQueue::State state = voqManager->GetState(port, prio);
            // std::cout << "check voq: " << port << " , " << prio << std::endl; 

            if (!m_protectedMap[{port, prio}]) {
                if (state == VirtualOutputQueue::State::STABLE) {
                    // std::cout << sram_buffer_occupy << ", " << stopEvictTh << std::endl;
                    if ((sram_buffer_occupy > alpha * sram_buffer_remain) 
                        && (totalByte > stopEvictTh)) {
                        // evict this voq
                        // std::cout << "evict port: " << port << ", prio: " << prio << std::endl;
                        voqManager->SetState(port, prio, VirtualOutputQueue::State::CONGEST);
                    }
                } else if (state == VirtualOutputQueue::State::CONGEST) {
                    if (totalByte <= stopEvictTh) {
                        voqManager->SetState(port, prio, VirtualOutputQueue::State::STABLE);
                    }
                }
            }
        }
    }

    // update weight
    for (uint32_t port = 0; port < m_nPort; port++) {
        for (uint32_t prio = 0; prio < m_nPriority; prio++) {
            uint64_t arrivalBytes = voqManager->GetNArrivalBytes(port, prio);
            uint64_t dequeueBytes = voqManager->GetNDequeudBytes(port, prio);
            if (arrivalBytes + dequeueBytes >= m_weightUpdateThreshold) {
                // update weight
                UpdateWeight(port, prio, arrivalBytes, dequeueBytes);
                // clear statistics
                voqManager->ClearArrivalBytes(port, prio);
                voqManager->ClearDequeuedBytes(port, prio);
            }
        }
    }

    // do evict
    if (dram_buffer_remain >= 1) {
        uint32_t step = 0;
        for (uint32_t i = 0; i < m_nWeight; i++) {
            step = (m_lastWeight + i) % m_nWeight;
            uint32_t &quota = m_quota[step];

            if (quota == 0) {
                // move to next weight
                continue;
            }

            bool found = false;
            for (uint32_t port = 0; port < m_nPort; port++) {
                for (uint32_t prio = 0; prio < m_nPriority; prio++) {
                    if (m_step[port][prio] == step + 1) {
                        if (voqManager->TryEvictOneBatch(
                            port, prio, write_buffer_required, dram_buffer_size, packetEvicted)) {
                            // find one batch
                            NS_ASSERT_MSG(quota >= 1, "TrafficAwareEvictionControl::DoCheckEviction: current step has no quota");
                            quota -= 1;
                            found = true;
                            break;
                        }
                    }
                }
            }

            if (found) {
                m_lastWeight = step;
                // set rank
                NS_ASSERT_MSG(
                    !packetEvicted.empty(), 
                    "TrafficAwareEvictionControl::DoCheckEviction: evict packets should not be empty");
                
                uint64_t lastRank = m_LastRank[step];
                uint64_t minRank = scheduler->GetMinRank();
                uint64_t newRank = std::max(lastRank, minRank) + step + 1;

                for (Ptr<QueueDiscItem> item : packetEvicted) {
                    // std::cout << item->GetPacket()->GetMmuUsedPort() << ", " << lastRank << ", " << minRank <<  ", " << newRank << std::endl;
                    item->GetPacket()->SetRank(newRank);
                }

                break;
            } else {
                // withdraw this quota
                quota = 0;
            }
        }

        // reset all quotas
        ResetQuota();

        // no queues to evict
        if (packetEvicted.empty()) {
            return false;
        }

        NS_ASSERT_MSG(
                !packetEvicted.empty(), 
                "TrafficAwareEvictionControl::DoCheckEviction: evict packets should not be empty");

        if (write_buffer_remain > write_buffer_allocated) {
            // wbuffer usage < 50%, forcely enqueue
            // std::cout << "forcely put into wcache" << std::endl;
            uint64_t newRank = packetEvicted[0]->GetPacket()->GetRank();
            m_maxRank = std::max(m_maxRank, newRank);
            m_LastRank[step] = newRank;
            // std::cout << step << ", " << m_maxRank << ", " << m_LastRank[step] << std::endl; 
            return true;
        }

        // wbuffer usage >= 50%, enqueue when rank >= (max_rank + min_rank) / 2
        uint64_t newRank = packetEvicted[0]->GetPacket()->GetRank();
        uint64_t minRank = scheduler->GetMinRank();
        if (newRank <= (minRank >> 1) + (m_maxRank >> 1)) {
            m_maxRank = std::max(m_maxRank, newRank);
            m_LastRank[step] = newRank;
            return true;
        }
        
        // move back to sram
        for (Ptr<QueueDiscItem> item : packetEvicted) {
            item->GetPacket()->SetLocation(Packet::Location::SRAM);
        }
        return false;
    }

    // dram have no space
    return false;
}

void
BandwidthAwareEvictionControl::UpdateWeight(uint32_t port, uint32_t prio, uint64_t arrivalBytes, uint64_t dequeueBytes)
{
    NS_LOG_FUNCTION(this);
    
    uint64_t diff = 0;
    // ignore negative
    if (arrivalBytes >= dequeueBytes) {
        diff = arrivalBytes - dequeueBytes;
    }
    
    // std::cout << "diff: " << diff << ", " << arrivalBytes << ", " << dequeueBytes << std::endl;
    NS_ASSERT_MSG(diff <= (arrivalBytes + dequeueBytes), "TrafficAwareEvictionControl::UpdateWeight: diff error");

    uint64_t th = GetUpdateThreshold();
    // weight map
    uint32_t step = 0;
    if (diff < (th >> 3)) {
        // < 1/8
        step = 8;
    } else if (diff < (th >> 2)) {
        // < 2/8
        step = 7;
    } else if (diff < ((th * 3) >> 3)) {
        // < 3/8
        step = 6;
    } else if (diff < (th >> 1)) {
        // < 4/8parameters
        step = 5;
    } else if (diff < ((th * 5) >> 3)) {
        // < 5/8
        step = 4;
    } else if (diff < ((th * 6)) >> 3) {
        // < 6/8
        step = 3;
    } else if (diff < ((th * 7)) >> 3) {
        // < 7/8
        step = 2;
    } else {
        // > 7/8
        step = 1;
    }

    NS_ASSERT_MSG(step > 0, "TrafficAwareEvictionControl::UpdateWeight: step not set");

    // save step
    // std::cout << "update weight: " << port << ", " << prio << ", " << step << std::endl;
    m_step[port][prio] = step;
}

void
BandwidthAwareEvictionControl::ResetQuota()
{
    NS_LOG_FUNCTION(this);

    for (uint32_t weight = 0; weight < m_nWeight; weight++) {
        if (m_quota[weight] != 0) {
            return;
        }
    }

    // reset quota
    for (uint32_t weight = 0; weight < m_nWeight; weight++) {
        m_quota[weight] = m_nWeight - weight;
    }
    m_lastWeight = m_nWeight - 1;
}

} // namespace ns3