//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#include "Common/Common.h"
#include <time.h>
#include <sys/time.h>
#include "ChakraPlatform.h"
#include "Common/DateUtilities.h"
#include "Core/Assertions.h"
#include "Exceptions/Throw.h"

#include <chrono>

namespace PlatformAgnostic
{
namespace DateTime
{
// This method is expected to return UTC time (See MSDN GetSystemTime)
// Important! When you update 5ms below to any other number, also update test/Date/xplatInterval.js 0->5 range
#define INTERVAL_FOR_TICK_BACKUP 5
    double HiResTimer::GetSystemTime()
    {
        unsigned long current = GetTickCount64();
        unsigned long diff = current - data.cacheTick;

        if (diff <= data.previousDifference || diff >= INTERVAL_FOR_TICK_BACKUP) // max *ms to respond system time changes
        {
            double currentTime = std::chrono::duration<double, std::milli>(std::chrono::system_clock::now().time_since_epoch()).count();

            // in case the system time wasn't updated backwards, and cache is still beyond...
            if (currentTime >= data.cacheSysTime && currentTime < data.cacheSysTime + INTERVAL_FOR_TICK_BACKUP)
            {
                data.previousDifference = static_cast<unsigned long>(-1); // Make sure next request won't use cache
                return data.cacheSysTime + INTERVAL_FOR_TICK_BACKUP; // wait for real time
            }

            data.previousDifference = 0;
            data.cacheSysTime = currentTime;
            data.cacheTick = current;

            return currentTime;
        }

        // tick count is circular. So, make sure tick wasn't cycled since the last request
        data.previousDifference = diff;
        return data.cacheSysTime + static_cast<double>(diff);
    }
#undef INTERVAL_FOR_TICK_BACKUP

    double HiResTimer::Now()
    {
        return GetSystemTime();
    }

} // namespace DateTime
} // namespace PlatformAgnostic
