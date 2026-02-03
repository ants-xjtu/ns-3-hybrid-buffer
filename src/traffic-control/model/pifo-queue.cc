#include "pifo-queue.h"

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("PIFOQueue");

NS_OBJECT_TEMPLATE_CLASS_DEFINE(PIFOQueue, Packet);
NS_OBJECT_TEMPLATE_CLASS_DEFINE(PIFOQueue, QueueDiscItem);

} // namespace ns3