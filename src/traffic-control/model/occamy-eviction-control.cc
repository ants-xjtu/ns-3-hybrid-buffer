#include "occamy-eviction-control.h"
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
NS_LOG_COMPONENT_DEFINE("OccamyEvictionControl");

NS_OBJECT_ENSURE_REGISTERED(OccamyEvictionControl);

TypeId
OccamyEvictionControl::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::OccamyEvictionControl")
            .SetParent<EvictionControl>()
            .SetGroupName("TrafficControl")
            .AddConstructor<OccamyEvictionControl>()
            .AddAttribute(
                "PortNum",
                "Number of port",
                UintegerValue(TrafficManager::MAX_PORT_NUM),
                MakeUintegerAccessor(&OccamyEvictionControl::SetNPort, &OccamyEvictionControl::GetNPort),
                MakeUintegerChecker<uint64_t>(1, TrafficManager::MAX_PRIORITY_NUM))
            .AddAttribute(
                "PriorityNum",
                "Number of priority per port",
                UintegerValue(TrafficManager::MAX_PRIORITY_NUM),
                MakeUintegerAccessor(&OccamyEvictionControl::SetNPriority, &OccamyEvictionControl::GetNPriority),
                MakeUintegerChecker<uint64_t>(1, TrafficManager::MAX_PRIORITY_NUM))
            .AddAttribute(
                "EvictAlphaPriomap",
                "The DT eviction alpha for each priority",
                FloatPriomapValue(FloatPriomap{{4, 2,  1, 3.0 / 4, 3.0 / 8, 5.0 / 16, 9.0 / 32, 17.0 / 64}}),
                MakeFloatPriomapAccessor(&OccamyEvictionControl::m_evictAlphaPerPriority),
                MakeFloatPriomapChecker())
            .AddAttribute(
                "StopEvictThPriomap",
                "The stop evict threshold for each priority",
                IntegerPriomapValue(IntegerPriomap{{88L << 10, 80L << 10, 72L << 10, 64L << 10, 56L << 10, 48L << 10, 40L << 10, 32L << 10}}),
                MakeIntegerPriomapAccessor(&OccamyEvictionControl::m_stopEvictThPerPriority),
                MakeIntegerPriomapChecker());
    ;
    return tid;
}

OccamyEvictionControl::OccamyEvictionControl()
{
    NS_LOG_FUNCTION(this);
}

OccamyEvictionControl::~OccamyEvictionControl()
{
    NS_LOG_FUNCTION(this);
}

void
OccamyEvictionControl::DoInitialize()
{
    NS_LOG_FUNCTION(this);
    
    m_lastPort.resize(m_nPriority);
    for (uint32_t prio = 0; prio < m_nPriority; prio++) {
        m_lastPort[prio] = m_nPort - 1; 
    }
}

void 
OccamyEvictionControl::SetNPort(uint32_t nPort)
{
    NS_LOG_FUNCTION(this);
    m_nPort = nPort;
}    

uint32_t 
OccamyEvictionControl::GetNPort() const
{
    NS_LOG_FUNCTION(this);
    return m_nPort;
}

void 
OccamyEvictionControl::SetNPriority(uint32_t nPriority)
{
    NS_LOG_FUNCTION(this);
    m_nPriority = nPriority;
}

uint32_t 
OccamyEvictionControl::GetNPriority() const
{
    NS_LOG_FUNCTION(this);
    return m_nPriority;
}

void 
OccamyEvictionControl::SetPriorityDTEvictAlpha(uint32_t prio, double alpha)
{
    NS_LOG_FUNCTION(this << prio << alpha);
    m_evictAlphaPerPriority[prio] = alpha;
}

double
OccamyEvictionControl::GetPriorityDTEvictAlpha(uint32_t prio) const
{
    NS_LOG_FUNCTION(this << prio);
    return m_evictAlphaPerPriority[prio];
}

void
OccamyEvictionControl::SetPriorityStopEvictTh(uint32_t prio, uint64_t th)
{
    NS_LOG_FUNCTION(this << prio << th);
    m_stopEvictThPerPriority[prio] = th;
}

uint64_t
OccamyEvictionControl::GetPriorityStopEvictTh(uint32_t prio) const
{
    NS_LOG_FUNCTION(this << prio);
    return m_stopEvictThPerPriority[prio];
}

bool
OccamyEvictionControl::DoCheckEviction(std::vector<Ptr<QueueDiscItem>> &packetEvicted)
{
    NS_LOG_FUNCTION(this);

    Ptr<OffChipBuffer> offChipBuffer = GetObject<OffChipBuffer>();
    Ptr<OnChipBuffer> onChipBuffer = GetObject<OnChipBuffer>();
    Ptr<VirtualOutputQueueManager> voqManager = GetObject<VirtualOutputQueueManager>();

    uint64_t dram_buffer_remain = offChipBuffer->GetNFreeOffChipBuffer();
    uint64_t write_buffer_remain = offChipBuffer->GetNFreeWriteBuffer();
    uint64_t sram_buffer_remain = onChipBuffer->GetNFreeOnChipBuffer();
    uint64_t dram_buffer_size = offChipBuffer->GetOffChipBufferSize();
    uint64_t write_buffer_size = offChipBuffer->GetWriteBufferSize();
    uint64_t write_buffer_required = dram_buffer_size / write_buffer_size; 

    // always keep queue in STABLE in occamy
    // since voq manager will dequeue packets from dram automaticlly 
    // when the head of queue is in dram

    // do evict
    if (dram_buffer_remain >= 1 && write_buffer_remain >= write_buffer_required) {
        // start from lowest priority
        for (uint32_t priority = m_nPriority; priority > 0; priority--) {
            uint32_t prio = priority - 1;
            uint32_t last = m_lastPort[prio];
            double alpha = GetPriorityDTEvictAlpha(prio);
            // Round Rubin per port
            for (uint32_t i = 0; i < m_nPort; i++) {
                uint32_t port = (last + i + 1) % GetNPort();
                uint64_t sram_buffer_occupy = voqManager->GetNSramBufferOccupy(port, prio);
                if (sram_buffer_occupy > alpha * sram_buffer_remain) {
                    // evict when queue len > DT evict threshold
                    // std::cout << sram_buffer_occupy << ", " << alpha << ", " << sram_buffer_remain << std::endl;
                    if (voqManager->TryEvictOneBatch(
                        port, prio, write_buffer_required, dram_buffer_size, packetEvicted)) {
                        // update last port
                        // std::cout << "evict one batch" << std::endl;
                        m_lastPort[prio] = port;
                        return true;
                    }
                }
            }
        }
    }

    // dram have no space
    return false;
}

} // namespace ns3