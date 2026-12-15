// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "protocol.h"
#include <cmath>

namespace lighting::sun {
// All event arithmetic uses UTC seconds since the FILETIME epoch. Only the
// Manager converts events to local wall time, separately for each instant.
constexpr int64_t day=86400, hour=3600, j2000=12591201600LL;
constexpr uint64_t ticks=10000000;
constexpr double rad=3.14159265358979323846/180.0;

class Sky {
    double north, horizontal, east;

    // USNO approximate solar coordinates and standard sunrise definition.
    // The sign of this difference changes at a solar altitude of -50 arcmin.
    // https://aa.usno.navy.mil/faq/sun_approx
    // https://aa.usno.navy.mil/faq/RST_defs
    double height(int64_t time) const {
        double days=double(time-j2000)/day;
        double anomaly=rad*(357.529+0.98560028*days);
        double mean=rad*(280.459+0.98564736*days);
        double longitude=mean+rad*(1.915*std::sin(anomaly)+0.020*std::sin(2*anomaly));
        double tilt=rad*(23.439-0.00000036*days);
        double ra=std::atan2(std::cos(tilt)*std::sin(longitude),std::cos(longitude));
        double sin_dec=std::sin(tilt)*std::sin(longitude);
        double angle=rad*(360.0*(time%day)/day-180.0)+east+mean-ra;
        return north*sin_dec+horizontal*std::sqrt(1-sin_dec*sin_dec)*std::cos(angle)+std::sin(rad*50/60);
    }

    // At high latitudes an entire night or day can fall between two hourly
    // samples. Refine the extrema before bracketing the horizon crossings.
    int64_t extremum(int64_t lo,int64_t hi,bool maximum) const {
        while (hi-lo>2) {
            auto step=(hi-lo)/3;
            if ((height(lo+step)<height(hi-step))==maximum) lo+=step;
            else hi-=step;
        }
        return (lo+hi)/2;
    }

public:
    explicit Sky(const solar_record &record) {
        double lat=solar_value(&record,0)*rad/100;
        north=std::sin(lat);
        horizontal=std::cos(lat);
        east=solar_value(&record,1)*rad/100;
    }

    bool light(int64_t time) const { return height(time)>=0; }

    // Callback receives the first whole second on the new side of the
    // horizon. Return true from the callback to finish the search early.
    template<class Visit> void crossings(int64_t start,int64_t end,Visit visit) const {
        int64_t left=start;
        double previous=height(start), current=height(start+hour);
        bool daylight=previous>=0;
        for (auto t=start+hour;t<=end;t+=hour) {
            double after=height(t+hour);
            int64_t right=t;
            if (t<end && ((current>previous && current>=after) || (current<previous && current<=after)))
                right=extremum(t-hour,t+hour,current>previous);
            bool rising=(right==t ? current : height(right))>=0;
            if (rising!=daylight) {
                auto lo=left,hi=right;
                while (hi-lo>1) {
                    auto mid=(lo+hi)/2;
                    if (light(mid)==daylight) lo=mid;
                    else hi=mid;
                }
                if (visit(hi,rising)) return;
                daylight=rising;
            }
            left=right;
            previous=current;
            current=after;
        }
    }
};

// A positive offset trims each night. A negative offset equivalently trims
// each day. This skips collapsed intervals and joins overlapping nights
// without inventing a switch at midnight, including at the date line.
inline Plan calculate(const solar_record &record,uint64_t utc) {
    if (!solar_valid(&record)) return {};
    Sky sky(record);
    int64_t now=utc/ticks, start=(now/day-2)*day, end=start+373*day;
    int offset=solar_value(&record,2);
    bool trim_night=offset>=0;
    int margin=std::abs(offset);
    Target inside=trim_night ? Target::On : Target::Off;
    Target outside=trim_night ? Target::Off : Target::On;
    Plan result{0,outside};
    int64_t begin=start;
    sky.crossings(start,end,[&](int64_t event,bool rise) {
        if (rise!=trim_night) {
            begin=event;
            return false;
        }
        int64_t first=begin+margin,last=event-margin;
        if (last<=first || last<=now) return false;
        if (first<=now) result={uint64_t(last)*ticks,inside};
        else result.next=uint64_t(first)*ticks;
        return true;
    });
    return result;
}
} // namespace lighting::sun
