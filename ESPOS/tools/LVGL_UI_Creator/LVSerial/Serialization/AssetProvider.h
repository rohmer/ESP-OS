#pragma once
#include "Json.h"
namespace Serialization
{
struct AssetProvider
{
    virtual ~AssetProvider() = default;
    virtual const void *Resolve(const lvjson::Json &asset) = 0;
    virtual lvjson::Json Save(const void *)
    {
        return nullptr;
    }
};
inline thread_local AssetProvider *currentAssetProvider = nullptr;
struct AssetScope
{
    AssetProvider *previous;
    explicit AssetScope(AssetProvider &provider) : previous(currentAssetProvider)
    {
        currentAssetProvider = &provider;
    }
    ~AssetScope()
    {
        currentAssetProvider = previous;
    }
};
} // namespace Serialization
