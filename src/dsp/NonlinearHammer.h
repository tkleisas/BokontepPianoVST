#pragma once

#include <algorithm>
#include <cmath>

namespace bokontep {

// Hunt-Crossley / Stulov nonlinear felt hammer model.
// Uses internal 4x sub-stepping during contact (~1-4 ms) for rock-solid
// numerical stability at all sample rates and hammer hardness settings.
class NonlinearHammer {
public:
    void prepare(double sampleRate) {
        sampleRate_ = sampleRate;
        reset();
    }

    void reset() {
        active_ = false;
        yHammer_ = 0.0;
        vHammer_ = 0.0;
        prevCompression_ = 0.0;
        detachSamples_ = 0;
    }

    void trigger(float midiVelocity,
                 float mass,
                 float stiffness,
                 float exponent,
                 float unaCordaAmount,
                 bool isUpright) {
        const float vel = std::clamp(midiVelocity, 0.01f, 1.0f);

        // Velocity-to-impact-speed mapping (m/s), realistic piano range ~0.25 to 5.2 m/s
        float speed = 0.25f + 5.0f * std::pow(vel, 1.45f);

        // Una corda behavior:
        // - Upright: hammer rail moves closer -> shorter throw -> lower impact speed
        // - Grand: shifts to softer felt zone -> lower stiffness
        if (isUpright) {
            speed *= (1.0f - 0.34f * unaCordaAmount);
            stiffness_ = static_cast<double>(stiffness) * (1.0 - 0.18 * unaCordaAmount);
        } else {
            speed *= (1.0f - 0.12f * unaCordaAmount);
            stiffness_ = static_cast<double>(stiffness) * (1.0 - 0.50 * unaCordaAmount);
        }

        mass_ = std::max(0.001, static_cast<double>(mass));
        exponent_ = std::clamp(static_cast<double>(exponent), 1.5, 3.8);
        hysteresis_ = 0.00018; // Felt viscoelastic hysteresis

        yHammer_ = 0.0;
        vHammer_ = static_cast<double>(speed);
        prevCompression_ = 0.0;
        detachSamples_ = 0;
        active_ = true;
    }

    // Returns the velocity wave delta_v = F / (2 * Z0) injected into the string.
    float step(float stringDisplacement, float stringImpedance) {
        if (!active_) {
            return 0.0f;
        }

        constexpr int kSubSteps = 8;
        const double dt = 1.0 / (sampleRate_ * static_cast<double>(kSubSteps));
        const double invMass = 1.0 / mass_;
        const double ys = static_cast<double>(stringDisplacement);
        const double z0 = std::max(0.05, static_cast<double>(stringImpedance));

        double forceAccum = 0.0;

        for (int s = 0; s < kSubSteps; ++s) {
            const double compression = yHammer_ - ys;
            double force = 0.0;

            if (compression > 0.0) {
                const double dCompDt = (compression - prevCompression_) / dt;
                const double hystTerm = std::clamp(1.0 + hysteresis_ * dCompDt, 0.2, 2.8);
                force = stiffness_ * std::pow(compression, exponent_) * hystTerm;
                force = std::min(force, 600.0);
                detachSamples_ = 0;
            } else {
                ++detachSamples_;
            }

            prevCompression_ = compression;

            // Semi-implicit Euler integration of hammer motion
            vHammer_ -= force * invMass * dt;
            yHammer_ += vHammer_ * dt;
            forceAccum += force;
        }

        // Disengage once hammer has clearly bounced away from string
        if (vHammer_ < 0.0 && detachSamples_ > kSubSteps * 6) {
            active_ = false;
        }

        const double avgForce = forceAccum / static_cast<double>(kSubSteps);
        // Scale into normalized audio velocity range
        const double deltaV = (avgForce / (2.0 * z0)) * 0.0085;
        return static_cast<float>(deltaV);
    }

    bool isActive() const { return active_; }

private:
    double sampleRate_ = 48000.0;
    double mass_ = 0.008;
    double stiffness_ = 5.0e7;
    double exponent_ = 2.5;
    double hysteresis_ = 0.00025;

    double yHammer_ = 0.0;
    double vHammer_ = 0.0;
    double prevCompression_ = 0.0;
    int detachSamples_ = 0;
    bool active_ = false;
};

} // namespace bokontep
