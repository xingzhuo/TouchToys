#pragma once
#include "tablet_buttons.h"
#include <cmath>
#include <utility>
#include <mutex>
namespace touchtoys::input {
struct TabletVolumeDecision {bool block{},sample{},freeze{},restore{},discard{};};
// Single connection, single worker, no OS calls. Suppression cannot arm until
// the reader proves neutral and the independently validated lease is ready.
class TabletVolumePolicy {
    TabletVolumeMode mode_;
    unsigned mask_{};
    bool armed_{},powerSequence_{},powerTimedOut_{};
    uint64_t powerSince_{},last_{};
public:
    explicit TabletVolumePolicy(TabletVolumeMode mode):mode_(mode){}
    TabletVolumeDecision Update(unsigned mask,uint64_t now,bool safe,bool neutralKnown,bool leaseReady)noexcept{
        const bool privileged=mode_==TabletVolumeMode::Block||mode_==TabletVolumeMode::Power;
        if(!safe||!neutralKnown||now<last_||(privileged&&!leaseReady)){
            mask_=0;armed_=powerSequence_=powerTimedOut_=false;last_=now;
            return {.discard=true};
        }
        last_=now;mask&=7;
        if(!armed_){
            armed_=mask==0;mask_=mask;
            return {.block=armed_&&mode_==TabletVolumeMode::Block&&leaseReady,.sample=armed_&&mode_==TabletVolumeMode::Restore};
        }
        if((mask&1)&&!(mask_&1)&&!powerSequence_){powerSequence_=true;powerSince_=now;}
        if(!mask){powerSequence_=false;powerTimedOut_=false;}
        if(powerSequence_&&now-powerSince_>=10000)powerTimedOut_=true;
        const bool wasVolume=(mask_&6)!=0,volume=(mask&6)!=0;mask_=mask;
        return {
            .block=leaseReady&&(mode_==TabletVolumeMode::Block||(mode_==TabletVolumeMode::Power&&powerSequence_&&!powerTimedOut_&&mask!=0)),
            .sample=mode_==TabletVolumeMode::Restore&&!volume&&!wasVolume,
            .freeze=mode_==TabletVolumeMode::Restore&&volume&&!wasVolume,
            .restore=mode_==TabletVolumeMode::Restore&&!volume&&wasVolume
        };
    }
};
inline bool PrivilegedTabletVolume(TabletVolumeMode mode)noexcept{return mode==TabletVolumeMode::Block||mode==TabletVolumeMode::Power;}
inline bool SameTabletVolumeTarget(const TabletButtonConfig& a,const TabletButtonConfig& b)noexcept{
    return a.mode==b.mode&&!a.path.empty()&&!a.volumeDevice.empty()&&a.path==b.path&&a.volumeDevice==b.volumeDevice;
}
struct TabletBlockSample {bool block{},known{};uint64_t tick{};};
// A live reader must renew its sample even while keys are idle. A blocked
// driver or stalled reader cannot sustain a pause with an old sample.
class TabletBlockMailbox {
    std::mutex lock_;
    std::optional<TabletBlockSample> sample_;
public:
    bool Publish(TabletBlockSample sample){
        std::lock_guard lock(lock_);
        const bool changed=!sample_||sample_->block!=sample.block||sample_->known!=sample.known;
        sample_=sample;return changed;
    }
    void Clear(){std::lock_guard lock(lock_);sample_.reset();}
    std::optional<TabletBlockSample> Read(uint64_t now){
        std::lock_guard lock(lock_);
        if(!sample_||now<sample_->tick||now-sample_->tick>750)return {};
        return sample_;
    }
};
struct TabletAudioSnapshot {std::wstring endpoint;float level{};bool muted{};uint64_t captured{};};
inline bool ValidTabletAudio(const TabletAudioSnapshot& s)noexcept{
    return !s.endpoint.empty()&&std::isfinite(s.level)&&s.level>=0&&s.level<=1;
}
class TabletAudioSequence {
    std::optional<TabletAudioSnapshot> baseline_,frozen_;
public:
    void Sample(std::optional<TabletAudioSnapshot> value){
        if(value&&ValidTabletAudio(*value))baseline_=std::move(value);else baseline_.reset();
    }
    void Freeze(uint64_t now){
        frozen_.reset();
        if(baseline_&&now>=baseline_->captured&&now-baseline_->captured<=250)frozen_=std::move(baseline_);
        baseline_.reset();
    }
    std::optional<TabletAudioSnapshot> Release(){baseline_.reset();return std::exchange(frozen_,std::nullopt);}
    void Discard()noexcept{baseline_.reset();frozen_.reset();}
    bool Frozen()const noexcept{return frozen_.has_value();}
};
inline bool MayRestoreTabletAudio(const TabletAudioSnapshot& before,const TabletAudioSnapshot& current,bool safe)noexcept{
    return safe&&ValidTabletAudio(before)&&ValidTabletAudio(current)&&before.endpoint==current.endpoint;
}
}