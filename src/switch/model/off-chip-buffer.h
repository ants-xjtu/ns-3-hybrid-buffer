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

#ifndef OFF_CHIP_BUFFER_H
#define OFF_CHIP_BUFFER_H

#include "switch-mmu.h"
#include "buffer-pool.h"

#include "ns3/callback.h"
#include "ns3/data-rate.h"
#include "ns3/event-id.h"
#include "ns3/node.h"
#include "ns3/nstime.h"
#include "ns3/ptr.h"
#include "ns3/traced-callback.h"


#include <unordered_map>

namespace ns3 {

  class Packet;
  class SwitchMmu;
  class BufferPool;
  
  /**
   *
   * \ingroup point-to-point
   *
   * \brief An off chip memory model.
   *
   * - About OffChipBuffer Model Architecture:
   * Simple schematic of typical hybrid off chip buffer model.
   *
   *      -----------------------------------
   *      | Off-Chip-Buffer Model           |
   *      |              -----------------  |
   *      |             |                 | |
   *      |  ------     | off-chip buffer | |
   *      | |wcache|____|     (DRAM)      | |
   *      | |______|    |                 | |
   *      |             |_________________| |
   *      -----------------------------------
   *
   * When it comes to write the data to the Off-Chip-Buffer.
   * The data flow simple schematic should be as below:
   *
   *      -----------------------------------
   *      | Off-Chip-Buffer Model           |
   *      |              -----------------  |
   *      |             |                 | |
   * packe|t ------     | off-chip buffer | |
   * -----|>|wcache|--->|     (DRAM)      | |
   *      | |______|    |                 | |
   *      |             |_________________| |
   *      -----------------------------------
   *
   * The data goes into wcache (SRAM), before it goes into DRAM(HBM).
   *
   * When it comes to read the data from the Off-Chip-Buffer.
   * The data flow simple schematic should be as below:
   *
   *      -----------------------------------
   *      | Off-Chip-Buffer Model           |
   *      |  ----                           |
   *      | |Map |_________________         |
   * -----|-|    |Check if in DRAM?|        |
   *      | |____|                 ↓        |
   *      | in|wcache?   -----------------  |
   *      |   ↓         |                 | |
   *      |  ------     | off-chip buffer | |
   * <----|-|wcache|    |     (DRAM)      | |
   *      | |______|    |                 | |
   * <----|-------------|_________________| |
   *      -----------------------------------
   *
   * If there is an Ask for fetching the data from Off-Chip-Buffer
   * Model. The model first check the packet map to find out where
   * the packet is(Wcache or DRAM). And then extract the data from
   * the data place, the reading overhead should be different.
   *
   * - About DRAM/HBM Working Simulation Model:
   * Compared with the network speed and the processing speed of the
   * switch chip, the W/R speed of HBM is very slow. To prevent the
   * slowest part of the system from slowing down the system speed.
   * Asynchronous communication should be used between the switch and
   * HBM. And To greatly improve the processing power and enhance
   * the flexibility of W/R ability. The HBM W/R share a same engine
   * and channel, and if there both request in Write and Read come in
   * the same time, the engine can only choose one to satisfy, and the
   * other one may need to be rescheduled to be finished.
   *
   * The detailed Working Model of OffChipBuffer in:
   * https://comet-cross-085.notion.site/How-did-we-design-OffChipBuffer-9149cd91d2af48b78569be1eaed2c2d4
   */
  class OffChipBuffer : public Object {
  public:
    /// \brief Structure that keeps the MMU statistics
    struct Stats {
      uint64_t nTotalDramStoredPackets;   //!< The Total Packets Num stored into off-chip buffer (including those have left)
      uint64_t nTotalWcacheStoredPackets; //!< The total number of packets stored into wcache (including those have left)
      
      //TODO: add more statics
      
      /// constructor
      Stats();
    };
   
    /**
     * \brief Get the TypeId
     *
     * \return The TypeId for this class
     */
    static TypeId GetTypeId();

    /**
     * \brief Contruct a OffChipBuffer.
     */
    OffChipBuffer();

    /**
     * \brief Destroy a offChipBuffer.
     */
    ~OffChipBuffer() override;

    /**
     * \brief Retrieve all the collected statistics.
     * \return the collected statistics.
     */
    const Stats& GetStats();

    /**
     * \brief Store a packet from Switch MMU.
     *
     * \param packet:the Ptr to Packet about the Ingress Packet.
     * \return true if the Switch Store operation is successful.
     */
    bool Write(Ptr<Packet> packet);

    /**
     * \brief Write packet to wcache. This should be called in ahead of actually writing to dram
     *
     * \param packet The ptr to packet about to write
     */
    void WritetoWcache(Ptr<Packet> packet);
    
    /**
     * \brief Fetch a packet from Model.
     *
     * \param packet:the Ptr to Packet about the Ingress Packet.
     * \return true if the Switch Fetch operation is successful.
     */
    bool Read(Ptr<Packet> packet);

    /**
     * \brief Callback from buffer pool.
     *
     * \param packet The packet that finished reading.
     */
    void ReadComplete(Ptr<Packet> pcaket);
  
    /**
     * \brief Set the SwitchMMU that owns this OffChipBuffer.
     *
     * \param mmu the mmu owns this OffChipBuffer.
     */
    bool SetMmu(Ptr<SwitchMmu> mmu);

    /**
     * \brief Get the SwicthMMU Reference that owns this OffChipBuffer.
     *
     * \return Ptr to SwitchMMU.
     */
    Ptr<SwitchMmu> GetMmu() const;

    /**
     * \brief Set the Write-in Cache Size.
     *
     * \param size The setting size of Write-in Cache. Write-in Cache
     * won't be larger than 1GB, so uint32_t will be enough.
     * \return true if the setting size is legal for Write-in Cache.
     */
    bool SetWcacheSize(uint32_t size);

    /**
     * \brief Get the Write-in Cache Size in this OffChipBuffer.
     *
     * \return size of the Write-in Cache.
     */
    uint32_t GetWcacheSize() const;

    /**
     * \brief Set the DRAM size in this OffChipBuffer.
     *
     * \param size The setting size of offchip buffer.
     * Offchip buffer may be very large even larger than 8GB,
     * so using uint64_t instead of uint32_t.
     *
     * \return true if the setting size is legal.
     */
    void SetDramSize(uint64_t size);

    /**
     * \brief Get the DRAM Size in this OffChipBuffer.
     *
     * \return the setting size.
     */
    uint64_t GetDramSize() const;

    /**
     * \brief Get the used bytes of wcache.
     *
     * \return the used bytes of wcache.
     */
    uint64_t GetWcacheUsed() const;

    /**
     * \brief Subtract write cache used size. This method should be called when a write request is 
     * finished or or read request hitting in write buffer.
     *
     * \param size The size that need to be subtracted.
     */
    void SubtractWcacheUsed(uint32_t size);
    
    /**
     * \brief Get the remain bytes of DRAM.
     *
     * \return the remain bytes of DRAM.
     */
    uint64_t GetDramRemain() const;

    /**
     * \brief Connect buffer pool and off chip buffer.
     *
     * \param bufferpool The ptr to buffer pool to be attached.
     */
    void AttachBufferPool(Ptr<BufferPool> bufferPool);
  private:
    static const uint64_t DEFAULT_WCACHE_SIZE = 400L << 10;       // 400KB

    Ptr<SwitchMmu> m_mmu; //<! Ptr to SwitchMmu Owning this OffChipBuffer.

    Ptr<Node> m_node; //<! Ptr to node which the OffChipBuffer attach to.

    Ptr<BufferPool> m_bufferPool; //<! Ptr to buffer pool which the OffChipBuffer attach to.

    uint32_t m_wcacheSize; //<! The Wcache Size

    uint32_t m_wcacheUsed; //<! Used Write-in Cache size.
    
    Stats m_stats; //!< The collected statistics

    /** OffChipBuffer read start trace source */
    TracedCallback<Ptr<const Packet>> m_traceDramReadStart;

    /**
     * OffChipBuffer write start trace source
     */
    TracedCallback<Ptr<const Packet>> m_traceDramWriteStart;

    /**
     * OffChipBuffer Read Complete trace source
     */
    TracedCallback<Ptr<const Packet>> m_traceDramReadComplete;

    /**
     * OffChipBuffer Write Complete trace source
     */
    TracedCallback<Ptr<const Packet>> m_traceDramWriteComplete;

    /**
     * OffChipBuffer WCache Read Complete trace source.
     */
    TracedCallback<Ptr<const Packet>> m_traceWcacheReadComplete;

    /**
     * OffChipBuffer WCache Write Complete trace source.
     */
    TracedCallback<Ptr<const Packet>> m_traceWcacheWriteComplete;
  };
} // namespace ns3

#endif /* OFF_CHIP_BUFFER_H */
