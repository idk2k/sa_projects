#pragma once
#include <vector>
#include <string>
#include <random>

class NeuralNet {
public:
    std::vector< int > topology;
    std::vector< float > weights;
    std::vector< float > biases;

    NeuralNet() = default;
    NeuralNet(const std::vector< int >& layers);

    void Randomize(std::mt19937& rng, float scale = 0.5f);
    std::vector< float > Forward(const std::vector< float >& inputs) const;
    float TrainStep(const std::vector< float >& inputs, const std::vector< float >& targets, float lr);
    void Mutate(std::mt19937& rng, float mutationRate, float sigma);

    bool SaveToFile(const std::string& filename) const;
    bool LoadFromFile(const std::string& filename);
};
