#ifndef QBB_POINT_TO_POINT_HELPER_H
#define QBB_POINT_TO_POINT_HELPER_H

#include "ns3/net-device-container.h"
#include "ns3/node-container.h"
#include "ns3/object-factory.h"

namespace ns3
{

class AttributeValue;
class Node;

class QbbPointToPointHelper
{
  public:
    QbbPointToPointHelper();

    void SetQueue(std::string type,
                  std::string n1 = "",
                  const AttributeValue& v1 = EmptyAttributeValue(),
                  std::string n2 = "",
                  const AttributeValue& v2 = EmptyAttributeValue(),
                  std::string n3 = "",
                  const AttributeValue& v3 = EmptyAttributeValue(),
                  std::string n4 = "",
                  const AttributeValue& v4 = EmptyAttributeValue());
    void SetQbbDeviceAttribute(std::string n1, const AttributeValue& v1);
    void SetPointToPointDeviceAttribute(std::string n1, const AttributeValue& v1);
    void SetChannelAttribute(std::string n1, const AttributeValue& v1);

    NetDeviceContainer Install(Ptr<Node> switchNode, Ptr<Node> hostNode);

  private:
    ObjectFactory m_queueFactory;
    ObjectFactory m_qbbDeviceFactory;
    ObjectFactory m_p2pDeviceFactory;
    ObjectFactory m_channelFactory;
};

} // namespace ns3

#endif
