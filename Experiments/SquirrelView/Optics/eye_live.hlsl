// Squirrel eye. Equisolid projection and eyelid curves adapted from
// Zambrini, Squirrel View, 2026, MIT (see Source/LICENSE).
// Post-process domain, scene colour after tonemapping, desktop SM6.
#if POST_PROCESS_MATERIAL && !SHADING_PATH_MOBILE
const int svScene = PPI_PostProcessInput0;
const int svDepth = PPI_SceneDepth;
const float3 svLuma = float3(.2627, .6780, .0593);
const float2 svAspect = float2(1., 9./16.);
float2 svUV = GetViewportUV(Parameters);
float2 svR = (svUV - .5) * svAspect;
float2 svS = svR * (36./42.);
float svS2 = dot(svS, svS);
float svCosH = sqrt(saturate(1. - svS2));
float svForward = max(.001, 1. - 2. * svS2);
float svScale = svCosH / (svForward * tan(radians(clamp(HFov, 1., 179.)) * .5));
float2 svP = svS * svScale / svAspect;
float2 svViewport = .5 + svP;
float2 svTex = ClampSceneTextureUV(ViewportUVToSceneTextureUV(svViewport, svScene), svScene);
float3 svBase = SceneTextureLookup(svTex, svScene, true).rgb;
float3 svRGB = svBase;
float svRadius = 2. * length(svR) / length(svAspect);
float svMix = saturate(LiveMix);

// Waking defocus is deliberately opt-in. Otherwise use a limited high-pass
// for the magnified centre, with a small radial colour fringe near the edge.
[branch]
if (Wake > .5)
{
    float2 svBlur = Wake * svScale * (36./42.) / float2(1920., 1080.);
    [unroll]
    for (int svTap = 0; svTap < 16; ++svTap)
    {
        float svA = svTap * 2.39996323;
        float2 svOff = float2(cos(svA), sin(svA)) * sqrt((svTap+.5)/16.);
        float2 svUVTap = ViewportUVToSceneTextureUV(svViewport + svBlur*svOff, svScene);
        svRGB += SceneTextureLookup(ClampSceneTextureUV(svUVTap, svScene), svScene, true).rgb;
    }
    svRGB *= 1./17.;
    svBase = svRGB;
}
else
{
    float2 svT = GetSceneTextureBufferSize(svScene).zw;
    float3 svLocal = 0.;
    [unroll]
    for (int svTap = 0; svTap < 4; ++svTap)
    {
        float2 svStep = svTap < 2 ? float2(svT.x, 0.) : float2(0., svT.y);
        svStep *= (svTap & 1) != 0 ? -1. : 1.;
        svLocal += SceneTextureLookup(ClampSceneTextureUV(svTex+svStep,svScene),svScene,true).rgb;
    }
    float3 svDetail = clamp(svRGB - .25*svLocal, -.065, .065);
    float2 svRed = ViewportUVToSceneTextureUV(.5 + svP * .99966, svScene);
    float2 svBlue = ViewportUVToSceneTextureUV(.5 + svP * 1.00034, svScene);
    svRGB.r = SceneTextureLookup(ClampSceneTextureUV(svRed,svScene),svScene,true).r;
    svRGB.b = SceneTextureLookup(ClampSceneTextureUV(svBlue,svScene),svScene,true).b;
    svRGB += svDetail * (.35 - .22*svRadius);
}

// Convert the actual dewarped camera ray to UE world coordinates. The light
// direction is the level's Autumn Sun, pitch -27, yaw 145, seen from the eye.
float3 svCameraRay = float3(2.*svS.x*svCosH, -2.*svS.y*svCosH, svForward);
float3 svWorldRay = normalize(mul(svCameraRay, (float3x3)ResolvedView.ViewToTranslatedWorld));
float svCosSun = saturate(dot(svWorldRay, float3(.72987, -.51106, .45399)));
float svZenith = smoothstep(.22, .98, svWorldRay.z);
float svFacing = svCosSun * svCosSun;
svFacing *= svFacing;
float svLobe = svFacing * svFacing;
float svSolarRadius = sqrt(saturate(2.*(1.-svCosSun)));

// Resolve optical coverage using neighbouring depth taps. This averages
// transmittance rather than depth, and never blurs the rendered colour.
// The sky mesh is a 320 m sphere. SceneDepth is in axial centimetres.
float2 svZUV = ViewportUVToSceneTextureUV(svViewport, svDepth);
float2 svDT = GetSceneTextureBufferSize(svDepth).zw;
float svHaze = 0., svSky = 0., svNear = 0., svOpen = 0.;
[unroll]
for (int svTap = 0; svTap < 5; ++svTap)
{
    float2 svStep = svTap < 2 ? float2(svDT.x,0.) : float2(0.,svDT.y);
    svStep *= (svTap & 1) != 0 ? -1. : 1.;
    float svWeight = svTap == 4 ? .40 : .15;
    float2 svCoord = ClampSceneTextureUV(svZUV + (svTap == 4 ? 0. : 1.35) * svStep, svDepth);
    float svZ = SceneTextureLookup(svCoord, svDepth, false).r;
    float svD = clamp(svZ * .01 / svForward, 0., 400.);
    float svSkyTap = smoothstep(125., 234., svD);
    svSky += svWeight * svSkyTap;
    svHaze += svWeight*(1.-svSkyTap) * (1.-exp2(-.0095*max(svD-1.,0.)));
    svNear += svWeight*(1.-smoothstep(.25,1.1,svD));
    if (svTap == 4)
        svOpen = svSkyTap;
}

float svL = dot(svRGB, svLuma);
float3 svTone = lerp(svL.xxx, svRGB, 1.043);
svTone += float3(.010,.002,-.009)*smoothstep(.34,.91,svL);
svTone += float3(-.002,0.,.006)*(1.-smoothstep(.03,.42,svL));
svTone *= 1.025 - .093*svNear;
float svSkyWeight = saturate(SkyStrength*svSky) * smoothstep(.22,.51,svL);
// Keep cloud detail. Apply more blue at high elevation, warmer horizon light
// in the sun-facing hemisphere, and protect existing near-white highlights.
float3 svSkyLift = lerp(float3(.163,.151,.127), float3(.050,.112,.179), svZenith);
svSkyLift += svLobe * float3(.105,.089,.058);
svTone += svSkyWeight*svSkyLift*(1.-smoothstep(.81,1.,svL));
float3 svAir = float3(.48,.55,.64)*(.93+.23*svZenith);
svAir += float3(1.,.80,.55)*(.18*svFacing + .54*svLobe*svLobe);
svTone = lerp(svTone, svAir, saturate(AirStrength * min(.31, svHaze) * (1.-.90*svNear)));

// Physical solar radius 0.00465 rad. The direct component needs the solar
// ray itself to be unobstructed. Forward scatter falls off with angle.
float svDisk = 1.-smoothstep(.0039, .0054, svSolarRadius);
float svAureole = exp2(-185.*(1.-svCosSun));
float svScatter = min(.25, svHaze) * svLobe * (1.-svNear);
float svEnergy = SunStrength * (svOpen*svDisk*.95 + svSky*svAureole*.21 + svScatter*.27);
svTone += float3(1.,.874,.673)*svEnergy;

// Light, neutral sensor grain. The paused game freezes it. This is arithmetic
// on the output pixel and game time only, with no particle overlay texture.
float2 svPixel = floor(GetPixelPosition(Parameters));
float svSeed = fmod(floor(View.GameTime * 30.), 61.);
float2 svHash = float2(dot(svPixel,float2(.06711056,.00583715)),
                       dot(svPixel,float2(-.0151706,.0589517)));
float2 svNoise = frac(52.982 * frac(svHash + svSeed*float2(.01721,.06117)));
svTone += (svNoise.x+svNoise.y-1.)*GrainStrength*(.0055+.013*sqrt(saturate(svL)));
svRGB = lerp(svBase, svTone, svMix);

// Both lids are closer than the focal plane. The upper one travels farther.
float svK = saturate(Lid);
float svOpenLid = pow(saturate(1.-svK),.85);
float svMid = .50+.17*svK;
float svEdge = 105./1080.;
float svX = svUV.x*2.-1.;
float svH = lerp(-svEdge, .8, svOpenLid)*(1.-.30*svX*svX*svOpenLid);
float svTop = svMid - svH*1.06;
float svBottom = svMid + svH*.86;
float svMask = smoothstep(svTop-svEdge,svTop+svEdge,svUV.y) *
              (1.-smoothstep(svBottom-svEdge,svBottom+svEdge,svUV.y));
float3 svLids = float3(.100,.016,.0001)*pow(saturate(Warm),1.35);
float svVig = 1.-(.15-.045*svMix)*pow(smoothstep(.35,1.12,svRadius),1.2);
return saturate(lerp(svLids, svRGB, pow(saturate(svMask),1.5))*svVig*saturate(Fade));
#else
return Original.rgb;
#endif
