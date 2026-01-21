// Real-time Granular Synthesizer for Bela
// Implements circular buffer for grain storage with analog hardware control
// Features: file position control, randomization, density adjustment, windowing

#include <Bela.h>
#include <libraries/AudioFile/AudioFile.h>
#include <cmath>

std::string gFilename = "synth.granular.wav";
std::vector<float> gSampleBuffer;
std::vector<float> gWindow;

float gGrainIntervalSeconds = 0.150;
int gGrainIntervalSamples;
int gGrainIntervalCounter = 0;

float gGrainSizeSeconds = 0.1;
int gGrainSizeSamples;
int gGrainRandomSample = 500;
float gMaxRandomRangeSec = 0.5;
int gMaxRandomRangeSamples;
int gWritePointer = 0;
int gReadPointer = 0;

AuxiliaryTask gGenerationTask;
std::vector<float> gGrainBuffer;

int gGrainPosSample = 0;

float grainConsumption()
{
    float retVal = gGrainBuffer[gReadPointer];
    gGrainBuffer[gReadPointer] = 0;
    gReadPointer = (gReadPointer + 1) % gGrainBuffer.size();
    return retVal;
}

void grainGeneration(int grainPos, int grainRandom)
{
    // Apply random offset to grain position
    if(grainRandom > 0) 
    {
        int randomOffset = (rand() % (2 * grainRandom)) - grainRandom; 
        grainPos += randomOffset;
    }
    
    // Boundary checking
    if(grainPos < 0)
        grainPos = 0;
    if(grainPos >= gSampleBuffer.size() - gGrainSizeSamples)
        grainPos = gSampleBuffer.size() - gGrainSizeSamples - 1;

    const float* grain = gSampleBuffer.data() + grainPos;
    float* circBuff = gGrainBuffer.data();
    const float* window = gWindow.data();
    
    // Calculate available space in circular buffer
    int spaceAvailable;
    if(gWritePointer <= gReadPointer)
        spaceAvailable = gReadPointer - gWritePointer;
    else
        spaceAvailable = gGrainBuffer.size() - gWritePointer + gReadPointer;

    if (spaceAvailable < gGrainSizeSamples) 
        return;

    // Case 1: Grain fits before buffer end
    if(gWritePointer + gGrainSizeSamples <= gGrainBuffer.size())
    {
        for (int n = 0; n < gGrainSizeSamples; ++n)
            circBuff[gWritePointer + n] += grain[n] * window[n];
    }
    // Case 2: Grain wraps around buffer end
    else
    {
        int samplesAtEnd = gGrainBuffer.size() - gWritePointer;
        int remainingSamples = gGrainSizeSamples - samplesAtEnd;
        
        for (int n = 0; n < samplesAtEnd; ++n)
            circBuff[gWritePointer + n] += grain[n] * window[n];
            
        for (int n = 0; n < remainingSamples; ++n)
            circBuff[n] += grain[samplesAtEnd + n] * window[samplesAtEnd + n];
    }
        
    gWritePointer = (gWritePointer + gGrainSizeSamples) % gGrainBuffer.size();
        
    // Error checking
    if(gReadPointer >= gGrainBuffer.size())
        rt_fprintf(stderr, "Read pointer out of bounds!\n");
    if(gWritePointer >= gGrainBuffer.size())
        rt_fprintf(stderr, "Write pointer out of bounds!\n");
}

void grainGeneration_Background(void*)
{
    grainGeneration(gGrainPosSample, gGrainRandomSample);
}

bool setup(BelaContext *context, void *userData)
{
    gSampleBuffer = AudioFileUtilities::loadMono(gFilename);
    if (gSampleBuffer.size() == 0)
    {
        rt_printf("Error loading audio file\n");
        return false;
    }
    
    rt_printf("Loaded '%s': %d frames (%.1f seconds)\n", 
              gFilename.c_str(), gSampleBuffer.size(),
              gSampleBuffer.size() / context->audioSampleRate);
                
    gGrainIntervalSamples = gGrainIntervalSeconds * context->audioSampleRate;
    gGrainSizeSamples = (int)(gGrainSizeSeconds * context->audioSampleRate);
    
    if (gGrainSizeSamples <= 0) 
        gGrainSizeSamples = 1;
    if (gGrainSizeSamples > gSampleBuffer.size()) 
        gGrainSizeSamples = gSampleBuffer.size() / 2;
        
    gGrainBuffer.resize(gGrainSizeSamples * 10);
    gMaxRandomRangeSamples = gMaxRandomRangeSec * context->audioSampleRate;
    
    // Generate Hann window
    gWindow.resize(gGrainSizeSamples);
    for(int n = 0; n < gGrainSizeSamples; n++)
    {
        float windowSample = n / ((float)gGrainSizeSamples - 1.0);
        gWindow[n] = 0.5 * (1 - cos(2 * M_PI * windowSample));
    }
    
    grainGeneration(gGrainPosSample, gGrainRandomSample);
    
    if((gGenerationTask = Bela_createAuxiliaryTask(&grainGeneration_Background, 90, "grain-generation")) == 0)
        return false;
    
    return true;
}

void render(BelaContext *context, void *userData)
{
    for(int n = 0; n < context->audioFrames; n++)
    {
        // Read analog inputs (every other sample)
        if(!(n % 2))
        {
            float input0 = analogRead(context, n/2, 0);
            gGrainPosSample = map(input0, 0, 3.3/4.096, 0, gSampleBuffer.size() - 1);

            float input1 = analogRead(context, n/2, 1);
            gGrainRandomSample = map(input1, 0, 3.3/4.096, 0, gMaxRandomRangeSamples);
            
            float input2 = analogRead(context, n/2, 2);
            gGrainIntervalSeconds = map(input2, 0, 3.3/4.096, 0.002, 0.500);
            gGrainIntervalSamples = gGrainIntervalSeconds * context->audioSampleRate;
        }
        
        // Schedule grain generation at specified interval
        gGrainIntervalCounter++;
        if(gGrainIntervalCounter >= gGrainIntervalSamples)
        {
            Bela_scheduleAuxiliaryTask(gGenerationTask);
            gGrainIntervalCounter = 0;
        }
        
        float out = grainConsumption();
        
        for(unsigned int channel = 0; channel < context->audioOutChannels; channel++)
            audioWrite(context, n, channel, out);
    }
}

void cleanup(BelaContext *context, void *userData)
{
}