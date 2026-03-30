#ifndef CREDIT_SCHEDULER_H
#define CREDIT_SCHEDULER_H

#include "virtual-output-queue.h"

#include "ns3/object.h"

#include <cstdint>
#include <vector>

namespace ns3 {
    class ScheduleNode : public Object {
      public:
        enum Policy {
            RR,
            SP
        };
      public:
        static TypeId GetTypeId();

        ScheduleNode();
        ~ScheduleNode();

        void SetPolicy(Policy policy);
        Policy GetPolicy() const;

        bool Schedule(uint32_t &credit, std::vector<Ptr<QueueDiscItem>>& items);
        bool Schedule(uint32_t size, uint32_t num, std::vector<Ptr<QueueDiscItem>>& items);
      protected:
        Policy m_policy;
        uint32_t m_rrIndex;
      private:
        virtual bool DoSchedule(uint32_t &credit, std::vector<Ptr<QueueDiscItem>>& items) = 0;
        virtual bool DoSchedule(uint32_t size, uint32_t num, std::vector<Ptr<QueueDiscItem>>& items) = 0;
    };

    class InternalNode : public ScheduleNode {
      public:
        static TypeId GetTypeId();
    
        InternalNode();
        ~InternalNode();

        void AddChild(Ptr<ScheduleNode> child);
        Ptr<ScheduleNode> GetChild(uint32_t index) const;
      private:
        std::vector<Ptr<ScheduleNode>> m_children;

        bool DoSchedule(uint32_t &credit, std::vector<Ptr<QueueDiscItem>>& items) override;
        bool DoSchedule(uint32_t size, uint32_t num, std::vector<Ptr<QueueDiscItem>>& items) override;
    };

    class LeafNode : public ScheduleNode {
      public:
        static TypeId GetTypeId();
    
        LeafNode();
        ~LeafNode();

        void AddChild(Ptr<VirtualOutputQueue> child);
        Ptr<VirtualOutputQueue> GetChild(uint32_t index) const;
      private:
        std::vector<Ptr<VirtualOutputQueue>> m_children;

        bool DoSchedule(uint32_t &credit, std::vector<Ptr<QueueDiscItem>>& items) override;
        bool DoSchedule(uint32_t size, uint32_t num, std::vector<Ptr<QueueDiscItem>>& items) override;
    };
}

#endif