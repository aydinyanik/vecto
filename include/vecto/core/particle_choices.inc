// Member, label, type, default, stable names.
VECTO_PARTICLE_CHOICE(dimension, "Dimension", ParticleDimension, planar, "2d", "3d")
VECTO_PARTICLE_CHOICE(region, "Emit From", ParticleRegion, boundary, "boundary", "interior")
VECTO_PARTICLE_CHOICE(direction, "Direction", ParticleDirection, curve_normal, "tangent", "curve_normal", "custom", "plane_normal")
VECTO_PARTICLE_CHOICE(side, "Normal Side", ParticleSide, left, "left", "right", "both", "outward", "inward")
VECTO_PARTICLE_CHOICE(selection, "Prototype Selection", ParticleSelection, sequential, "sequential", "random", "weighted")
VECTO_PARTICLE_CHOICE(orientation, "Orientation", ParticleOrientation, world, "world", "camera", "velocity")
VECTO_PARTICLE_CHOICE(direction_space, "Direction Space", ParticleDirectionSpace, artboard, "source", "artboard")
