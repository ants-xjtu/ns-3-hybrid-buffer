#ifndef HYBRID_BUFFER_MATRIX_STAR_SIM_HELPER_H
#define HYBRID_BUFFER_MATRIX_STAR_SIM_HELPER_H

#include "../applications/traffic-matrix-scenario.h"
#include "star-sim-helper.h"

namespace ns3
{

namespace hb
{

class MatrixStarSimHelper : public StarSimHelper
{
  public:
    MatrixStarSimHelper(std::string simName,
                        Time start = Seconds(0),
                        Time stop = Seconds(1));
    ~MatrixStarSimHelper() override;

    void LoadTrafficMatrixFile(const std::string& path);
    void SetTrafficMatrixScenario(const TrafficMatrixScenario& scenario);
    void SetPktSize(uint32_t size);
    void SetMatrixRateScale(double scale);
    void SetMeanOnTime(Time meanOnTime);
    void SetParetoHurst(double hurst);
    void CreateTraffic() override;

  private:
    bool m_hasScenario;
    TrafficMatrixScenario m_scenario;
    uint32_t m_pktSize;
    double m_matrixRateScale;
    Time m_meanOnTime;
    double m_paretoHurst;
};

} // namespace hb

} // namespace ns3

#endif
