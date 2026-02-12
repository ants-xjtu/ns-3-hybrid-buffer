#ifndef PIFO_H
#define PIFO_H

#include "ns3/queue.h"

namespace ns3
{

/**
 * \ingroup pifo queue
 *
 * \brief A Push-In-First-Out packet queue
 */
template <typename Item, typename Comparator>
class PIFOQueue : public Queue<Item>
{
  public:
    /**
     * \brief Get the type ID.
     * \return the object TypeId
     */
    static TypeId GetTypeId();
    /**
     * \brief DropTailQueue Constructor
     *
     * Creates a droptail queue with a maximum size of 100 packets by default
     */
    PIFOQueue();

    ~PIFOQueue() override;

    bool Enqueue(Ptr<Item> item) override;
    Ptr<Item> Dequeue() override;
    Ptr<Item> Remove() override;
    Ptr<const Item> Peek() const override;

  private:
    using Queue<Item>::GetContainer;
    using Queue<Item>::DoEnqueue;
    using Queue<Item>::DoDequeue;
    using Queue<Item>::DoRemove;
    using Queue<Item>::DoPeek;

    Comparator m_compare;

    NS_LOG_TEMPLATE_DECLARE; //!< redefinition of the log component
};

struct PIFODefaultComparator
{
    bool operator()(Ptr<QueueDiscItem> a, Ptr<QueueDiscItem> b) {
        return a->GetPacket()->GetRank() <= b->GetPacket()->GetRank();
    }

    bool operator()(Ptr<Packet> a, Ptr<Packet> b) {
        return a->GetRank() <= b->GetRank();
    }
};

/**
 * Implementation of the templates declared above.
 */

template <typename Item, typename Comparator>
TypeId
PIFOQueue<Item, Comparator>::GetTypeId()
{
    static TypeId tid =
        TypeId(GetTemplateClassName<PIFOQueue<Item, Comparator>>())
            .SetParent<Queue<Item>>()
            .SetGroupName("TrafficControl")
            .template AddConstructor<PIFOQueue<Item, Comparator>>()
            .AddAttribute("MaxSize",
                          "The max queue size",
                          QueueSizeValue(QueueSize("100p")),
                          MakeQueueSizeAccessor(&QueueBase::SetMaxSize, &QueueBase::GetMaxSize),
                          MakeQueueSizeChecker());
    return tid;
}

template <typename Item, typename Comparator>
PIFOQueue<Item, Comparator>::PIFOQueue()
    : Queue<Item>(),
      NS_LOG_TEMPLATE_DEFINE("PIFOQueue")
{
    NS_LOG_FUNCTION(this);
}

template <typename Item, typename Comparator>
PIFOQueue<Item, Comparator>::~PIFOQueue()
{
    NS_LOG_FUNCTION(this);
}

template <typename Item, typename Comparator>
bool
PIFOQueue<Item, Comparator>::Enqueue(Ptr<Item> item)
{
    NS_LOG_FUNCTION(this << item);

    typename Queue<Item>::ConstIterator it;
    for (it = GetContainer().begin(); it != GetContainer().end(); ++it) {
        if (!m_compare(*it, item)) {
          break;
        }
    }

    return DoEnqueue(it, item);
}

template <typename Item, typename Comparator>
Ptr<Item>
PIFOQueue<Item, Comparator>::Dequeue()
{
    NS_LOG_FUNCTION(this);

    Ptr<Item> item = DoDequeue(GetContainer().begin());

    NS_LOG_LOGIC("Popped " << item);

    return item;
}

template <typename Item, typename Comparator>
Ptr<Item>
PIFOQueue<Item, Comparator>::Remove()
{
    NS_LOG_FUNCTION(this);

    Ptr<Item> item = DoRemove(GetContainer().begin());

    NS_LOG_LOGIC("Removed " << item);

    return item;
}

template <typename Item, typename Comparator>
Ptr<const Item>
PIFOQueue<Item, Comparator>::Peek() const
{
    NS_LOG_FUNCTION(this);

    return DoPeek(GetContainer().begin());
}

// The following explicit template instantiation declarations prevent all the
// translation units including this header file to implicitly instantiate the
// DropTailQueue<Packet> class and the DropTailQueue<QueueDiscItem> class. The
// unique instances of these classes are explicitly created through the macros
// NS_OBJECT_TEMPLATE_CLASS_DEFINE (DropTailQueue,Packet) and
// NS_OBJECT_TEMPLATE_CLASS_DEFINE (DropTailQueue,QueueDiscItem), which are included
// in drop-tail-queue.cc
extern template class PIFOQueue<Packet, PIFODefaultComparator>;
extern template class PIFOQueue<QueueDiscItem, PIFODefaultComparator>;

template <typename Item, typename Comparator = PIFODefaultComparator>
class PIFOQueue;

} // namespace ns3

#endif /* PIFO_H */
