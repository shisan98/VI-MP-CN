/* page_texture_slots.c: where page_texture.cpp's methods are in their tables, from the SDK's C declarations. */
#define CINTERFACE
#include <windows.h>

#include <d3d12.h>
#include <stddef.h>

const int kSdkSlotExecute = (int)(offsetof(ID3D12CommandQueueVtbl, ExecuteCommandLists) / sizeof(void*));
const int kSdkSlotReset = (int)(offsetof(ID3D12GraphicsCommandListVtbl, Reset) / sizeof(void*));
const int kSdkSlotLegacy = (int)(offsetof(ID3D12GraphicsCommandListVtbl, ResourceBarrier) / sizeof(void*));
const int kSdkSlotBarrier = (int)(offsetof(ID3D12GraphicsCommandList7Vtbl, Barrier) / sizeof(void*));
