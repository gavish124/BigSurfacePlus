//
//  SurfaceMotionCues.hpp
//  SurfaceMotionCues
//
//  Makes the Vehicle Motion Cues of macOS work with the motion sensor of the Surface Pro 9.
//

#ifndef SurfaceMotionCues_hpp
#define SurfaceMotionCues_hpp

#include "../helpers.hpp"

// Only there so that this kext is loaded early enough for Lilu
class EXPORT SurfaceMotionCues : public IOService {
    OSDeclareDefaultStructors(SurfaceMotionCues);

public:
    IOService* probe(IOService* provider, SInt32* score) override;
};

#endif /* SurfaceMotionCues_hpp */
