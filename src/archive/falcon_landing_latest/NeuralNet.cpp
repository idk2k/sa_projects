#include "NeuralNet.h"
#include <cmath>
#include <fstream>
#include <algorithm>

NeuralNet::NeuralNet(const std::vector<int> &layers) : topology(layers)
{
    size_t totalWeights = 0;
    size_t totalBiases = 0;
    for (size_t i = 1; i < topology.size(); ++i)
    {
        totalWeights += (size_t)topology.at(i - 1) * (size_t)topology.at(i);
        totalBiases += (size_t)topology.at(i);
    }
    weights.resize(totalWeights, 0.0f);
    biases.resize(totalBiases, 0.0f);
}

void NeuralNet::Randomize(std::mt19937 &rng, float scale)
{
    size_t wIdx = 0;
    size_t bIdx = 0;
    for (size_t l = 1; l < topology.size(); ++l)
    {
        int inSize = topology.at(l - 1);
        int outSize = topology.at(l);
        float stdDev = scale * std::sqrt(2.0f / (float)(inSize + outSize));
        std::normal_distribution<float> dist(0.0f, stdDev);

        for (int i = 0; i < inSize * outSize; ++i)
        {
            weights.at(wIdx++) = dist(rng);
        }
        for (int i = 0; i < outSize; ++i)
        {
            biases.at(bIdx++) = 0.0f;
        }
    }
}

std::vector<float> NeuralNet::Forward(const std::vector<float> &inputs) const
{
    if (topology.size() < 2 || weights.empty() || inputs.size() != (size_t)topology[0])
    {
        return std::vector<float>(topology.empty() ? 2 : topology.back(), 0.0f);
    }
    std::vector<float> current = inputs;
    size_t wIdx = 0;
    size_t bIdx = 0;

    for (size_t l = 1; l < topology.size(); ++l)
    {
        int inSize = topology.at(l - 1);
        int outSize = topology.at(l);
        std::vector<float> next(outSize, 0.0f);

        for (int o = 0; o < outSize; ++o)
        {
            float sum = biases.at(bIdx++);
            for (int i = 0; i < inSize; ++i)
            {
                sum += current.at(i) * weights.at(wIdx++);
            }
            next.at(o) = std::tanh(sum);
        }
        current = std::move(next);
    }
    return current;
}

float NeuralNet::TrainStep(const std::vector<float> &inputs, const std::vector<float> &targets, float lr)
{
    size_t numLayers = topology.size();
    std::vector<std::vector<float>> activations(numLayers);
    activations.at(0) = inputs;

    size_t wIdx = 0;
    size_t bIdx = 0;
    for (size_t l = 1; l < numLayers; ++l)
    {
        int inSize = topology.at(l - 1);
        int outSize = topology.at(l);
        activations.at(l).resize(outSize, 0.0f);

        for (int o = 0; o < outSize; ++o)
        {
            float sum = biases.at(bIdx++);
            for (int i = 0; i < inSize; ++i)
            {
                sum += activations.at(l - 1).at(i) * weights.at(wIdx++);
            }
            activations.at(l).at(o) = std::tanh(sum);
        }
    }

    std::vector<std::vector<float>> deltas(numLayers);
    int lastIdx = (int)numLayers - 1;
    int lastSize = topology.at(lastIdx);
    deltas.at(lastIdx).resize(lastSize, 0.0f);

    float loss = 0.0f;
    for (int o = 0; o < lastSize; ++o)
    {
        float y = activations.at(lastIdx).at(o);
        float err = y - targets.at(o);
        loss += 0.5f * err * err;
        deltas.at(lastIdx).at(o) = err * (1.0f - y * y);
    }

    std::vector<size_t> layerWeightOffset(numLayers, 0);
    std::vector<size_t> layerBiasOffset(numLayers, 0);
    size_t wOff = 0, bOff = 0;
    for (size_t l = 1; l < numLayers; ++l)
    {
        layerWeightOffset.at(l) = wOff;
        layerBiasOffset.at(l) = bOff;
        wOff += (size_t)topology.at(l - 1) * (size_t)topology.at(l);
        bOff += (size_t)topology.at(l);
    }

    for (int l = lastIdx - 1; l >= 1; --l)
    {
        int curSize = topology.at(l);
        int nextSize = topology.at(l + 1);
        deltas.at(l).resize(curSize, 0.0f);
        size_t nextWOff = layerWeightOffset.at(l + 1);

        for (int i = 0; i < curSize; ++i)
        {
            float errSum = 0.0f;
            for (int o = 0; o < nextSize; ++o)
            {
                errSum += deltas.at(l + 1).at(o) * weights.at(nextWOff + o * curSize + i);
            }
            float y = activations.at(l).at(i);
            deltas.at(l).at(i) = errSum * (1.0f - y * y);
        }
    }

    for (size_t l = 1; l < numLayers; ++l)
    {
        int inSize = topology.at(l - 1);
        int outSize = topology.at(l);
        size_t curWOff = layerWeightOffset.at(l);
        size_t curBOff = layerBiasOffset.at(l);

        for (int o = 0; o < outSize; ++o)
        {
            float d = deltas.at(l).at(o);
            biases.at(curBOff + o) -= lr * d;
            for (int i = 0; i < inSize; ++i)
            {
                weights.at(curWOff + o * inSize + i) -= lr * d * activations.at(l - 1).at(i);
            }
        }
    }

    return loss;
}

void NeuralNet::Mutate(std::mt19937 &rng, float mutationRate, float sigma)
{
    std::uniform_real_distribution<float> prob(0.0f, 1.0f);
    std::normal_distribution<float> noise(0.0f, sigma);

    for (float &w : weights)
    {
        if (prob(rng) < mutationRate)
        {
            w += noise(rng);
        }
    }
    for (float &b : biases)
    {
        if (prob(rng) < mutationRate)
        {
            b += noise(rng);
        }
    }
}

bool NeuralNet::SaveToFile(const std::string &filename) const
{
    std::ofstream out(filename, std::ios::binary);
    if (!out.is_open())
        return false;

    uint32_t numLayers = (uint32_t)topology.size();
    out.write((const char *)&numLayers, sizeof(numLayers));
    out.write((const char *)topology.data(), numLayers * sizeof(int));

    uint32_t wSize = (uint32_t)weights.size();
    uint32_t bSize = (uint32_t)biases.size();
    out.write((const char *)&wSize, sizeof(wSize));
    out.write((const char *)&bSize, sizeof(bSize));
    out.write((const char *)weights.data(), wSize * sizeof(float));
    out.write((const char *)biases.data(), bSize * sizeof(float));
    return true;
}

bool NeuralNet::LoadFromFile(const std::string &filename)
{
    std::ifstream in(filename, std::ios::binary);
    if (!in.is_open())
        return false;

    uint32_t numLayers = 0;
    in.read((char *)&numLayers, sizeof(numLayers));
    if (numLayers < 2 || numLayers > 16)
        return false;

    topology.resize(numLayers);
    in.read((char *)topology.data(), numLayers * sizeof(int));

    uint32_t wSize = 0, bSize = 0;
    in.read((char *)&wSize, sizeof(wSize));
    in.read((char *)&bSize, sizeof(bSize));

    weights.resize(wSize);
    biases.resize(bSize);
    in.read((char *)weights.data(), wSize * sizeof(float));
    in.read((char *)biases.data(), bSize * sizeof(float));
    return in.good();
}
