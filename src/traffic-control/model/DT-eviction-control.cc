#include "DT-eviction-control.h"
#include "eviction-control.h"
#include "off-chip-buffer.h"
#include "on-chip-buffer.h"
#include "traffic-manager.h"
#include "virtual-output-queue-manager.h"
#include "virtual-output-queue.h"

#include "ns3/uinteger.h"

#include <cstdint>
#include <vector>

namespace ns3
{
NS_LOG_COMPONENT_DEFINE("DTEvictionControl");

NS_OBJECT_ENSURE_REGISTERED(DTEvictionControl);

TypeId
DTEvictionControl::GetTypeId()
{
    static TypeId tid = 
        TypeId("ns3::DTEvictionControl")
            .SetParent<EvictionControl>()
            .SetGroupName("TrafficControl")
            .AddConstructor<DTEvictionControl>()
            .AddAttribute(
                "PortNum",
                "Number of port",
                UintegerValue(TrafficManager::MAX_PORT_NUM),
                MakeUintegerAccessor(&DTEvictionControl::SetNPort, &DTEvictionControl::GetNPort),
                MakeUintegerChecker<uint64_t>(1, TrafficManager::MAX_PRIORITY_NUM))
            .AddAttribute(
                "PriorityNum",
                "Number of priority per port",
                UintegerValue(TrafficManager::MAX_PRIORITY_NUM),
                MakeUintegerAccessor(&DTEvictionControl::SetNPriority, &DTEvictionControl::GetNPriority),
                MakeUintegerChecker<uint64_t>(1, TrafficManager::MAX_PRIORITY_NUM))
            .AddAttribute(
                "EvictAlphaPriomap",
                "The DT eviction alpha for each priority",
                FloatPriomapValue(FloatPriomap{{4, 2,  1, 3.0 / 4, 3.0 / 8, 5.0 / 16, 9.0 / 32, 17.0 / 64}}),
                MakeFloatPriomapAccessor(&DTEvictionControl::m_evictAlphaPerPriority),
                MakeFloatPriomapChecker())
            .AddAttribute(
                "StopEvictThPriomap",
                "The stop evict threshold for each priority",
                IntegerPriomapValue(IntegerPriomap{{88L << 10, 80L << 10, 72L << 10, 64L << 10, 56L << 10, 48L << 10, 40L << 10, 32L << 10}}),
                MakeIntegerPriomapAccessor(&DTEvictionControl::m_stopEvictThPerPriority),
                MakeIntegerPriomapChecker());
    ;
    return tid;
}

DTEvictionControl::DTEvictionControl()
{
    NS_LOG_FUNCTION(this);
}

DTEvictionControl::~DTEvictionControl()
{
    NS_LOG_FUNCTION(this);
}

void
DTEvictionControl::DoInitialize()
{
    NS_LOG_FUNCTION(this);
    
    m_lastPort.resize(m_nPriority);
    for (uint32_t prio = 0; prio < m_nPriority; prio++) {
        m_lastPort[prio] = m_nPort - 1; 
    }
}

void 
DTEvictionControl::SetNPort(uint32_t nPort)
{
    NS_LOG_FUNCTION(this);
    m_nPort = nPort;
}    

uint32_t 
DTEvictionControl::GetNPort() const
{
    NS_LOG_FUNCTION(this);
    return m_nPort;
}

void 
DTEvictionControl::SetNPriority(uint32_t nPriority)
{
    NS_LOG_FUNCTION(this);
    m_nPriority = nPriority;
}

uint32_t 
DTEvictionControl::GetNPriority() const
{
    NS_LOG_FUNCTION(this);
    return m_nPriority;
}

void 
DTEvictionControl::SetPriorityDTEvictAlpha(uint32_t prio, double alpha)
{
    NS_LOG_FUNCTION(this << prio << alpha);
    m_evictAlphaPerPriority[prio] = alpha;
}

double
DTEvictionControl::GetPriorityDTEvictAlpha(uint32_t prio) const
{
    NS_LOG_FUNCTION(this << prio);
    return m_evictAlphaPerPriority[prio];
}

void
DTEvictionControl::SetPriorityStopEvictTh(uint32_t prio, uint64_t th)
{
    NS_LOG_FUNCTION(this << prio << th);
    m_stopEvictThPerPriority[prio] = th;
}

uint64_t
DTEvictionControl::GetPriorityStopEvictTh(uint32_t prio) const
{
    NS_LOG_FUNCTION(this << prio);
    return m_stopEvictThPerPriority[prio];
}

bool
DTEvictionControl::DoCheckEviction(std::vector<Ptr<QueueDiscItem>> &packetEvicted)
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
                    if ((sram_buffer_occupy > alpha * sram_buffer_remain) 
                        && (sram_buffer_occupy > stopEvictTh)) {
                        // evict this voq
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

    // do evict
    if (dram_buffer_remain >= 1 && write_buffer_remain >= write_buffer_required) {
        // start from lowest priority
        for (uint32_t priority = m_nPriority; priority > 0; priority--) {
            uint32_t prio = priority - 1;
            uint32_t last = m_lastPort[prio];
            // Round Rubin per port
            for (uint32_t i = 0; i < m_nPort; i++) {
                uint32_t port = (last + i + 1) % GetNPort();
                // std::cout << port << ", " << prio << std::endl;
                if (voqManager->GetState(port, prio) == VirtualOutputQueue::State::CONGEST) {
                    // only evict congest voq
                    if (voqManager->TryEvictOneBatch(
                        port, prio, write_buffer_required, dram_buffer_size, packetEvicted)) {
                        // update last port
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