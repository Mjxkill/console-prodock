    .section .rodata
    .align 2
    .global l3_cloud_400
    .type l3_cloud_400, %object
l3_cloud_400:
    .incbin "assets/cloud_400.rgb565"
    .size l3_cloud_400, 192000
    .align 2
    .global l3_cloud_640
    .type l3_cloud_640, %object
l3_cloud_640:
    .incbin "assets/cloud_640.rgb565"
    .size l3_cloud_640, 460800
    .section .note.GNU-stack,"",@progbits
