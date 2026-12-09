; kernel/switch.asm - 태스크 스택 전환
;
; void context_switch_stack(uint32_t* save_esp, uint32_t new_esp)
; cdecl 의 callee-saved 레지스터(ebp, ebx, esi, edi)만 현재 스택에 저장하고 esp 를 바꾼 뒤 복원한다.
; 새 태스크의 초기 스택은 [edi esi ebx ebp][ret=task_start] 모양으로 만들어 두므로
; 첫 전환에서도 같은 경로(pop 4번 + ret)로 task_start 에 들어간다.

BITS 32

global context_switch_stack
context_switch_stack:
    mov eax, [esp + 4]
    mov edx, [esp + 8]
    push ebp
    push ebx
    push esi
    push edi
    mov [eax], esp
    mov esp, edx
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret
