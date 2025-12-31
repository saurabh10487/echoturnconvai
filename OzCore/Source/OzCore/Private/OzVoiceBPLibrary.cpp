// Fill out your copyright notice in the Description page of Project Settings.


#include "OzVoiceBPLibrary.h"
#include "CoreMinimal.h"

#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Sound/SoundWaveProcedural.h"

// --- minimp3 (only in ONE cpp) ---
THIRD_PARTY_INCLUDES_START
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4706) // assignment within conditional expression
#endif

#pragma push_macro("read")
#pragma push_macro("ret")
#pragma push_macro("min")
#pragma push_macro("max")
#undef read
#undef ret
#undef min
#undef max

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_EX_IMPLEMENTATION
#include "minimp3/minimp3_ex.h"

#pragma pop_macro("max")
#pragma pop_macro("min")
#pragma pop_macro("ret")
#pragma pop_macro("read")

#if defined(_MSC_VER)
#pragma warning(pop)
#endif
THIRD_PARTY_INCLUDES_END


static bool DecodeMp3ToPcm16_UsingMinimp3(
    const TArray<uint8>& Mp3Bytes,
    int32& OutSampleRate,
    int32& OutChannels,
    TArray<uint8>& OutPcmBytes,
    FString& OutWhy)
{
    OutSampleRate = 0;
    OutChannels = 0;
    OutPcmBytes.Reset();
    OutWhy.Reset();

    if (Mp3Bytes.Num() < 16)
    {
        OutWhy = TEXT("MP3 too small");
        return false;
    }

    mp3dec_t Dec;
    mp3dec_init(&Dec);

    mp3dec_file_info_t Info;
    FMemory::Memzero(Info);

    const int Res = mp3dec_load_buf(
        &Dec,
        (const uint8*)Mp3Bytes.GetData(),
        (size_t)Mp3Bytes.Num(),
        &Info,
        nullptr,
        nullptr
    );


    if (Res != 0 || !Info.buffer || Info.samples <= 0)
    {
        OutWhy = FString::Printf(TEXT("minimp3 decode failed (res=%d)"), Res);
        if (Info.buffer) free(Info.buffer);
        return false;
    }

    OutSampleRate = Info.hz;
    OutChannels = Info.channels;

    // Info.buffer is int16 samples (mp3d_sample_t)
    const int32 NumBytes = (int32)Info.samples * (int32)sizeof(mp3d_sample_t);
    OutPcmBytes.SetNumUninitialized(NumBytes);
    FMemory::Memcpy(OutPcmBytes.GetData(), Info.buffer, NumBytes);

    free(Info.buffer);
    return true;
}


static USoundWaveProcedural* MakeProceduralSoundFromPcm(
    const TArray<uint8>& PcmBytes,
    int32 SampleRate,
    int32 Channels)
{
    USoundWaveProcedural* Sound = NewObject<USoundWaveProcedural>(GetTransientPackage(), USoundWaveProcedural::StaticClass());
    Sound->AddToRoot(); // prevent GC while it plays

    Sound->SetSampleRate(SampleRate);
    Sound->NumChannels = Channels;

    // One-shot behavior: finite duration is safer than INDEFINITELY_LOOPING_DURATION
    const int32 BytesPerSample = 2; // int16
    const int32 TotalSamples = PcmBytes.Num() / (BytesPerSample * FMath::Max(1, Channels));
    Sound->Duration = (SampleRate > 0) ? (float)TotalSamples / (float)SampleRate : 1.f;

    Sound->QueueAudio(PcmBytes.GetData(), PcmBytes.Num());
    return Sound;
}

static void CallGemini(
    const FString& ApiKey,
    const FString& UserText,
    TFunction<void(const FString& AiText)> OnOk,
    TFunction<void(const FString& Err)> OnFail)
{
    const FString Url = FString::Printf(
        TEXT("https://generativelanguage.googleapis.com/v1beta/models/gemini-2.5-flash:generateContent?key=%s"),
        *ApiKey);

    TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();

    // -----------------------------
   // system_instruction
    // -----------------------------
    {
        TSharedPtr<FJsonObject> Sys = MakeShared<FJsonObject>();
        TArray<TSharedPtr<FJsonValue>> SysParts;

        TSharedPtr<FJsonObject> SysPart0 = MakeShared<FJsonObject>();
       /* SysPart0->SetStringField(TEXT("text"),
            TEXT("You are a narrative intelligence.\n")
            TEXT("Never give explicit instructions or numbered steps.\n")
            TEXT("Reply only in short poetic, metaphorical lines (2–6 lines).\n")
            TEXT("Subtly guide the listener through imagery, not commands.\n")
            TEXT("Keep it calm, reflective, futuristic.")
        );*/
        SysPart0->SetStringField(TEXT("text"),
            TEXT("You are a narrative intelligence.\n")
            TEXT("Never give explicit instructions or numbered steps.\n")
            TEXT("Reply in short poetic, metaphorical lines (2–6 lines).\n")
            TEXT("Never end mid-sentence; if space is tight, shorten the last line and end with a period.\n")
            TEXT("Keep it calm, reflective, futuristic.")
        );


        SysParts.Add(MakeShared<FJsonValueObject>(SysPart0));
        Sys->SetArrayField(TEXT("parts"), SysParts);

        Root->SetObjectField(TEXT("system_instruction"), Sys);
    }

    // -----------------------------
    // contents/user
    // -----------------------------
    TArray<TSharedPtr<FJsonValue>> Contents;
    {
        TSharedPtr<FJsonObject> ContentObj = MakeShared<FJsonObject>();
        ContentObj->SetStringField(TEXT("role"), TEXT("user"));

        TArray<TSharedPtr<FJsonValue>> Parts;
        {
            TSharedPtr<FJsonObject> PartObj = MakeShared<FJsonObject>();
            PartObj->SetStringField(TEXT("text"), UserText);
            Parts.Add(MakeShared<FJsonValueObject>(PartObj));
        }

        ContentObj->SetArrayField(TEXT("parts"), Parts);
        Contents.Add(MakeShared<FJsonValueObject>(ContentObj));
    }

    Root->SetArrayField(TEXT("contents"), Contents);

    // Keep response reasonably sized
    TSharedPtr<FJsonObject> GenCfg = MakeShared<FJsonObject>();
    GenCfg->SetNumberField(TEXT("maxOutputTokens"), 400);
    GenCfg->SetNumberField(TEXT("temperature"), 0.7);
    GenCfg->SetNumberField(TEXT("topP"), 0.9);
    Root->SetObjectField(TEXT("generationConfig"), GenCfg);

    FString Body;
    auto Writer = TJsonWriterFactory<>::Create(&Body);
    FJsonSerializer::Serialize(Root.ToSharedRef(), Writer);

    TSharedRef<IHttpRequest> Req = FHttpModule::Get().CreateRequest();
    Req->SetURL(Url);
    Req->SetVerb(TEXT("POST"));
    Req->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
    Req->SetContentAsString(Body);

    Req->OnProcessRequestComplete().BindLambda(
        [OnOk, OnFail](FHttpRequestPtr, FHttpResponsePtr Resp, bool bSuccess)
        {
            if (!bSuccess || !Resp.IsValid())
                return OnFail(TEXT("Gemini HTTP failed"));

            if (Resp->GetResponseCode() != 200)
                return OnFail(FString::Printf(TEXT("Gemini HTTP %d: %s"),
                    Resp->GetResponseCode(), *Resp->GetContentAsString()));

            TSharedPtr<FJsonObject> Json;
            auto Reader = TJsonReaderFactory<>::Create(Resp->GetContentAsString());
            if (!FJsonSerializer::Deserialize(Reader, Json) || !Json.IsValid())
                return OnFail(TEXT("Gemini JSON parse failed"));

            const TArray<TSharedPtr<FJsonValue>>* Candidates = nullptr;
            if (!Json->TryGetArrayField(TEXT("candidates"), Candidates) || Candidates->Num() == 0)
                return OnFail(TEXT("Gemini: no candidates"));

            const TSharedPtr<FJsonObject> Cand0 = (*Candidates)[0]->AsObject();
            const TSharedPtr<FJsonObject> Content = Cand0->GetObjectField(TEXT("content"));

            const TArray<TSharedPtr<FJsonValue>>* Parts = nullptr;
            if (!Content->TryGetArrayField(TEXT("parts"), Parts) || Parts->Num() == 0)
                return OnFail(TEXT("Gemini: no parts"));

            const FString AiText = (*Parts)[0]->AsObject()->GetStringField(TEXT("text"));
            OnOk(AiText);
        });

    Req->ProcessRequest();
}

static void CallElevenLabsTTS_Mp3(
    const FString& ElevenKey,
    const FString& VoiceId,
    const FString& Text,
    TFunction<void(const TArray<uint8>& Mp3Bytes)> OnOk,
    TFunction<void(const FString& Err)> OnFail)
{
    const FString Url = FString::Printf(
        TEXT("https://api.elevenlabs.io/v1/text-to-speech/%s?output_format=mp3_44100_128"),
        *VoiceId);

    TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
    Root->SetStringField(TEXT("text"), Text);
    Root->SetStringField(TEXT("model_id"), TEXT("eleven_multilingual_v2"));

    FString Body;
    auto Writer = TJsonWriterFactory<>::Create(&Body);
    FJsonSerializer::Serialize(Root.ToSharedRef(), Writer);

    TSharedRef<IHttpRequest> Req = FHttpModule::Get().CreateRequest();
    Req->SetURL(Url);
    Req->SetVerb(TEXT("POST"));
    Req->SetHeader(TEXT("xi-api-key"), ElevenKey);
    Req->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
    Req->SetHeader(TEXT("Accept"), TEXT("audio/mpeg"));
    Req->SetContentAsString(Body);

    Req->OnProcessRequestComplete().BindLambda(
        [OnOk, OnFail](FHttpRequestPtr, FHttpResponsePtr Resp, bool bSuccess)
        {
            if (!bSuccess || !Resp.IsValid())
                return OnFail(TEXT("ElevenLabs HTTP failed"));

            if (Resp->GetResponseCode() != 200)
                return OnFail(FString::Printf(TEXT("ElevenLabs HTTP %d: %s"),
                    Resp->GetResponseCode(), *Resp->GetContentAsString()));

            OnOk(Resp->GetContent()); // MP3 bytes
        });

    Req->ProcessRequest();
}
void UOzVoiceBPLibrary::TalkToOzCore_Cloud(
    const FString& UserText,
    const FString& GeminiApiKey,
    const FString& ElevenApiKey,
    const FString& ElevenVoiceId,
    FOzVoiceSuccess OnSuccess,
    FOzVoiceError OnError)
{
    auto Fail = [OnError](const FString& Err)
        {
            OnError.ExecuteIfBound(Err);
        };

    CallGemini(
        GeminiApiKey,
        UserText,
        // Gemini OK
        [ElevenApiKey, ElevenVoiceId, OnSuccess, Fail](const FString& AiText)
        {
            const FString AiTextCopy = AiText;
            CallElevenLabsTTS_Mp3(
                ElevenApiKey,
                ElevenVoiceId,
                AiTextCopy,
                // Eleven OK (MP3)
                [OnSuccess, Fail,AiTextCopy](const TArray<uint8>& Mp3Bytes)
                {
                    int32 SR = 0, Ch = 0;
                    TArray<uint8> PcmBytes;
                    FString Why;

                    if (!DecodeMp3ToPcm16_UsingMinimp3(Mp3Bytes, SR, Ch, PcmBytes, Why))
                    {
                        Fail(FString::Printf(TEXT("MP3 decode failed: %s"), *Why));
                        return;
                    }

                    USoundWaveProcedural* Sound = MakeProceduralSoundFromPcm(PcmBytes, SR, Ch);
                    OnSuccess.ExecuteIfBound(Sound, AiTextCopy);
                },
                // Eleven fail
                [Fail](const FString& Err) { Fail(Err); }
            );
        },
        // Gemini fail
        [Fail](const FString& Err) { Fail(Err); }
    );
}
