// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Sound/SoundWaveProcedural.h"
#include "OzVoiceBPLibrary.generated.h"

//DECLARE_DYNAMIC_DELEGATE_OneParam(FOzVoiceSuccess, USoundWaveProcedural*, Sound);
DECLARE_DYNAMIC_DELEGATE_TwoParams(FOzVoiceSuccess, USoundWave*, Sound, const FString&, AiText);

DECLARE_DYNAMIC_DELEGATE_OneParam(FOzVoiceError, const FString&, Error);

UCLASS()
class OZCORE_API UOzVoiceBPLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

public:
    UFUNCTION(BlueprintCallable, Category = "OzCore|Voice")
    static void TalkToOzCore_Cloud(
        const FString& UserText,
        const FString& GeminiApiKey,
        const FString& ElevenApiKey,
        const FString& ElevenVoiceId,
        FOzVoiceSuccess OnSuccess,
        FOzVoiceError OnError
    );
};
