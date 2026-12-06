#pragma once

#include <cmath>
#include <numbers>

#include <Gamma/Domain.h>
#include <Gamma/scl.h>

#include "lib/dsp/fmoperator.hpp"
#include "lib/dsp/triangle_wave.hpp"

namespace otto::dsp {
  // Based on an implementation by Aaron Krajeski (Public Domain)
  /// Nonlinear 4-pole Moog-style ladder lowpass.
  ///
  /// All math is single precision: the Pi's Cortex-A7 NEON unit has no double support,
  /// and doubles here were a measurable part of Nuke's per-voice cost.
  /// Use setCutoffRamp() to change the cutoff from control-rate code without zipper noise.
  template<class Tv = float, class Tp = float, class Td = gam::DomainObserver>
  struct MoogLadder : public Td {
    MoogLadder(Tp frq = Tp(1000), Tp res = Tp(0.2))
    {
      set(frq, res);
    }

    void onDomainChange(double r) {}

    Tv operator()(Tv in)
    {
      if (ramp_ > 0) {
        p += dp_;
        k += dk_;
        resonance += dres_;
        --ramp_;
      }
      float x = in - resonance * stage[3];

      stage[0] = x * p + delay[0] * p - k * stage[0];
      stage[1] = stage[0] * p + delay[1] * p - k * stage[1];
      stage[2] = stage[1] * p + delay[2] * p - k * stage[2];
      stage[3] = stage[2] * p + delay[3] * p - k * stage[3];

      stage[3] -= (stage[3] * stage[3] * stage[3]) * (1.f / 6.f);

      delay[0] = x;
      delay[1] = stage[0];
      delay[2] = stage[1];
      delay[3] = stage[2];

      return stage[3];
    }

    void setResonance(float r)
    {
      res = r;
      const float target = r * (t2 + 6.f * t1) / (t2 - 6.f * t1);
      if (ramp_ > 0) {
        dres_ = (target - resonance) / float(ramp_);
      } else {
        resonance = target;
      }
    }

    /// Set the cutoff (Hz) immediately
    void setCutoff(float c)
    {
      ramp_ = 0;
      calc_coeffs(c);
      p = p_target_;
      k = k_target_;
      setResonance(res);
    }

    /// Glide linearly to a new cutoff (Hz) over the next `n` samples
    void setCutoffRamp(float c, int n)
    {
      calc_coeffs(c);
      const float res_target = res * (t2 + 6.f * t1) / (t2 - 6.f * t1);
      const float inv_n = 1.f / float(n);
      dp_ = (p_target_ - p) * inv_n;
      dk_ = (k_target_ - k) * inv_n;
      dres_ = (res_target - resonance) * inv_n;
      ramp_ = n;
    }

    void set(Tp frq, Tp res)
    {
      this->res = res;
      setCutoff(frq);
    }

  private:
    void calc_coeffs(float c)
    {
      const float cutoff = 2.f * c * float(Td::ups());
      p_target_ = cutoff * (1.8f - 0.8f * cutoff);
      k_target_ = 2.f * gam::scl::mapSinSS(cutoff) - 1.f; // mapSinSS(x) = sin(x * pi/2)
      t1 = (1.f - p_target_) * 1.386249f;
      t2 = 12.f + t1 * t1;
    }

    float res = 0.2f;    // Underlying resonance value [0, 1]
    float resonance = 0; // Derived quantity
    float stage[4] = {0, 0, 0, 0};
    float delay[4] = {0, 0, 0, 0};
    float p = 0;
    float k = 0;
    float t1 = 0;
    float t2 = 12;
    // Linear ramp towards the coefficients for a new cutoff
    float p_target_ = 0;
    float k_target_ = 0;
    float dp_ = 0;
    float dk_ = 0;
    float dres_ = 0;
    int ramp_ = 0;
  };


  struct MoogSawOffset {
    MoogSawOffset(float frq = 440) : phaser_(gam::AccumPhase<>(frq, 0, 1)) {}

    float triangular(const float t) const
    {
      // This requires that t is always [0, 1]
      if (t < P) return t / P;
      return (1 - t) / (1 - P);
    }

    /// Generate next sample
    float operator()() noexcept
    {
      phaser_.nextPhase();
      return (std::numbers::pi - 2 * std::numbers::pi * P) * triangular(phaser_.phase());
    };

    void freq(float frq)
    {
      P = 0.9924f - 0.00002151f * frq;
      phaser_.freq(frq);
    }

  private:
    gam::AccumPhase<> phaser_;
    float P = 0.5;
  };

  struct MoogSawOffset2 {
    /// Generate next sample
    float operator()() noexcept
    {
      return (std::numbers::pi - 2 * std::numbers::pi * P) * (1 + tri_()) * 0.5;
    };

    void freq(float frq)
    {
      P = 0.9924f - 0.00002151f * frq;
      tri_.freq(frq);
      tri_.setDutyCycle(P);
    }

  private:
    dsp::TrianglePW<> tri_;
    float P = 0.5;
  };

  template<class Tv = gam::real, class Tp = gam::real>
  struct MoogSawEQ {
    MoogSawEQ(Tp frq = 440)
    {
      freq(frq);
    }

    void freq(Tp frq)
    {
      Tv frq2 = frq * frq;
      g = 0.54 + 4.473e-5;
      a = 0.6398 - 2.417e-4 * frq + 1.335e-8 * frq2;
      b = 0.3894 - 3.102e-4 * frq + 2.217e-8 * frq2;
    }

    Tv operator()(Tv in)
    {
      inPrev = in;
      return outPrev = g * (in - b * inPrev) + a * outPrev;
    }

  private:
    Tv g, a, b = 0;
    Tv inPrev = 0;
    Tv outPrev = 0;
  };

  template<class Tv = float, class Tp = float, class Td = gam::DomainObserver>
  struct MoogSaw : public Td {
    MoogSaw(Tp frq = Tp(440))
    {
      onDomainChange(1);
      freq(frq);
    }
    void onDomainChange(double r)
    {
      // setCutoff(mFreq);
    }

    Tp freq()
    {
      return saw.freq();
    }
    void freq(Tp frq)
    {
      saw.freq(frq);
      filter.freq(frq);
    }

    Tv phase()
    {
      return saw.phase();
    }
    void phase(Tv ph)
    {
      saw.phase(ph);
    }
    Tv nextPhase()
    {
      return saw.nextPhase();
    }

    Tv operator()()
    {
      return filter(saw());
    }

  private:
    gam::Saw<> saw;
    MoogSawEQ<> filter;
  };

  // TODO: implement the rest
  enum struct LfoType {
    // static, // (doesn't reset) mod: shape, ---
    rising,  // mod: attack, speedmod
    falling, // mod: decays, speedmod
    // random, // (doesn't reset) mod: randomness (random-walk-range), interpolation
  };


  template<class Tv = float, class Tp = float, class Td = gam::DomainObserver>
  struct MyLFO : public Td {
    MyLFO(Tp frq = 1, LfoType t = LfoType::falling)
    {
      freq(frq);
      setType(t, 3.f);
      reset();
    }

    void freq(Tp frq) noexcept
    {
      speed = frq;
    }

    void setType(LfoType t, Tp ramp_time)
    {
      switch (t) {
        case LfoType::rising: curve.set(ramp_time, 0.f, 0.f, 1.f); break;
        case LfoType::falling: curve.set(ramp_time, 0.f, 1.f, 0.f); break;
      }
    }

    void set(Tp frq, LfoType t, Tp mod1, Tp mod2)
    {
      freq(frq);
      setType(t, mod1);
    }

    void reset()
    {
      curve.reset();
    }

    Tv next()
    {
      float c = curve();
      float current_speed = speed * (1 - mod2 * (1 - c));
      lfo.freq(speed);
      val = lfo.cos();
      // lfo.freq(current_speed);
      // val = lfo.cos() * c;
      return val;
    }

    Tv value()
    {
      return val;
    }

  private:
    Tv val = 0.f;
    Tv speed = 1.f;
    Tv mod2 = 0.f;
    gam::LFO<> lfo;
    gam::Curve<> curve = {1.f, 0.f, 1.f, 0.f}; // straight line curve
  };


  /// ADS (Attack, Decay, Sustain) envelope

  /// This is a two-segment envelope that starts at -Sustain, rises
  /// to 1-Sustain and then falls back to 0
  /// The attack is the rise length, the decay is the length until
  /// hitting the sustain level, zero.
  /// This envelope is useful for Minimoog-style envelope generators for
  /// modulating a parameter around a central value. In this case, add 1
  /// and scale by some amount before applying
  ///
  /// \tparam Tv	value (sample) type
  /// \tparam Tp	parameter type
  /// \tparam Td	domain observer type
  /// \ingroup Envelope
  template<class Tv = gam::real, class Tp = gam::real, class Td = gam::DomainObserver>
  class ADS : public gam::Env<2, Tv, Tp, Td> {
  public:
    /// \param[in] att	Attack length
    /// \param[in] dec	Decay length
    /// \param[in] sus	Sustain level (skew between attack and decay levels)
    /// \param[in] crv	Curvature of all segments
    ADS(Tp att = Tp(0.01), Tp dec = Tp(0.1), Tv sus = Tv(0.5), Tp crv = Tp(1))
    {
      this->sustainPoint(2);
      this->levels(-sus, 1 - sus, 0);
      attack(att).decay(dec);
      this->curves(crv, -crv);
    }

    /// Set attack length
    ADS& attack(Tp len)
    {
      return setLen(0, len);
    }

    /// Set decay length
    ADS& decay(Tp len)
    {
      return setLen(1, len);
    }

    /// Set sustain level
    ADS& sustain(Tv val)
    {
      this->levels()[0] = -val;
      this->levels()[1] = 1 - val;
      this->levels()[2] = 0;
      return *this;
    }

    /// Get attack length
    Tp attack() const
    {
      return this->lengths()[0];
    }

    /// Get decay length
    Tp decay() const
    {
      return this->lengths()[1];
    }

    /// Get sustain level
    Tv sustain() const
    {
      return -this->levels()[0];
    }

  protected:
    ADS& setLen(int i, Tp v)
    {
      this->lengths()[i] = v;
      return *this;
    }
  };
} // namespace otto::dsp
