/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
/*
 * Copyright (c) 2007, 2008 University of Washington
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
 */

#include "qbb-channel.h"

#include "qbb-net-device.h"

#include "ns3/log.h"
#include "ns3/packet.h"
#include "ns3/simulator.h"
#include "ns3/trace-source-accessor.h"

#include <fstream>
#include <iostream>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("QbbChannel");

NS_OBJECT_ENSURE_REGISTERED(QbbChannel);

TypeId
QbbChannel::GetTypeId(void)
{
    static TypeId tid = TypeId("ns3::QbbChannel")
                            .SetParent<Channel>()
                            .AddConstructor<QbbChannel>()
                            .AddAttribute("Delay",
                                          "Transmission delay through the channel",
                                          TimeValue(Seconds(0)),
                                          MakeTimeAccessor(&QbbChannel::m_delay),
                                          MakeTimeChecker())
                            .AddTraceSource("TxRxQbb",
                                            "Trace source indicating transmission of packet from "
                                            "the QbbChannel, used by the Animation interface.",
                                            MakeTraceSourceAccessor(&QbbChannel::m_txrxQbb),
                                            "ns3::Packet::TracedCallback");
    return tid;
}

//
// By default, you get a channel that
// has an "infitely" fast transmission speed and zero delay.
QbbChannel::QbbChannel()
    : PointToPointChannel(),
      m_delay(Seconds(0.)),
      m_nDevices(0)
{
    NS_LOG_FUNCTION_NOARGS();
    m_nDevices = 0;
}

void
QbbChannel::Attach(Ptr<PointToPointNetDevice> device)
{
    PointToPointChannel::Attach(device);
}

bool
QbbChannel::TransmitStart(Ptr<const Packet> p, Ptr<PointToPointNetDevice> pppSrc, Time txTime)
{
    NS_LOG_FUNCTION(this << p << pppSrc);
    NS_LOG_LOGIC("UID is " << p->GetUid() << ")");

    NS_ASSERT(PointToPointChannel::IsInitialized());

    uint32_t wire = pppSrc == PointToPointChannel::GetSource(0) ? 0 : 1;
    Ptr<PointToPointNetDevice> dst = PointToPointChannel::GetDestination(wire);
    Ptr<QbbNetDevice> qbbDst = DynamicCast<QbbNetDevice>(dst);
    if (qbbDst != nullptr)
    {
        Simulator::ScheduleWithContext(dst->GetNode()->GetId(),
                                       txTime + m_delay,
                                       &QbbNetDevice::Receive,
                                       qbbDst,
                                       p->Copy());
    }
    else
    {
        Simulator::ScheduleWithContext(dst->GetNode()->GetId(),
                                       txTime + m_delay,
                                       &PointToPointNetDevice::Receive,
                                       dst,
                                       p->Copy());
    }

    // Call the tx anim callback on the net device
    m_txrxQbb(p, pppSrc, dst, txTime, txTime + m_delay);
    return true;
}

std::size_t
QbbChannel::GetNDevices(void) const
{
    return PointToPointChannel::GetNDevices();
}

Ptr<PointToPointNetDevice>
QbbChannel::GetPointToPointDevice(std::size_t i) const
{
    return PointToPointChannel::GetPointToPointDevice(i);
}

Ptr<QbbNetDevice>
QbbChannel::GetQbbDevice(std::size_t i) const
{
    return DynamicCast<QbbNetDevice>(PointToPointChannel::GetPointToPointDevice(i));
}

Ptr<NetDevice>
QbbChannel::GetDevice(std::size_t i) const
{
    return GetPointToPointDevice(i);
}

Time
QbbChannel::GetDelay(void) const
{
    return m_delay;
}

Ptr<QbbNetDevice>
QbbChannel::GetSource(uint32_t i) const
{
    return DynamicCast<QbbNetDevice>(PointToPointChannel::GetSource(i));
}

Ptr<QbbNetDevice>
QbbChannel::GetDestination(uint32_t i) const
{
    return DynamicCast<QbbNetDevice>(PointToPointChannel::GetDestination(i));
}

bool
QbbChannel::IsInitialized(void) const
{
    return PointToPointChannel::IsInitialized();
}

} // namespace ns3
